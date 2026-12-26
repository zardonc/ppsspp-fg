// Copyright (c) 2012- PPSSPP Project.
// SPDX-License-Identifier: GPL-3.0-or-later
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 3.0 or later.
// This program is distributed without any warranty; see the GNU General
// Public License for details. See ext/lsfg-vk/LICENSE.md.

#include "lsfg_game.h"
#include "Common/GPU/Vulkan/VulkanContext.h"
#include "Common/GPU/Vulkan/VulkanPresentation.h"
#include "lsfg_game_bridge.h"

#include "Common/System/System.h"
#include <cassert>
#include <cmath>
#include <deque>
#include <mutex>
#include <vector>

namespace {
std::mutex frameMutex;
AndroidLSFGFrame currentFrame;
std::string dllStatus = "Not selected";

class GamePresentation : public VulkanPresentation {
public:
	GamePresentation(VulkanContext *vulkan, const std::string &directory) : directory_(directory) {
		Recreate(vulkan);
	}
	~GamePresentation() override {
		lsfg_nx_destroy(runtime_);
	}
	void Destroy(VulkanContext *vulkan) override {
		resetRuntime();
		vulkan->DestroySwapchain();
		vulkan->DestroySurface();
	}
	bool Recreate(VulkanContext *vulkan) override {
		resetRuntime();
		attempted_ = false;
		sequence_ = 0;
		stableFrames_ = 0;
		extent_ = vulkan->GetRealSwapchainExtent();
		format_ = vulkan->GetRealSwapchainFormat();
		uint32_t count = 0;
		if (vkGetSwapchainImagesKHR(vulkan->GetDevice(), vulkan->GetSwapchain(), &count, nullptr) != VK_SUCCESS) return false;
		images_.resize(count);
		if (vkGetSwapchainImagesKHR(vulkan->GetDevice(), vulkan->GetSwapchain(), &count, images_.data()) != VK_SUCCESS) return false;
		images_.resize(count);
		for (VkImage image : images_) {
			// Android can return null images for a swapchain that was replaced or failed to present.
			if (image == VK_NULL_HANDLE) return false;
		}
		const auto &properties = vulkan->GetPhysicalDeviceProperties().properties;
		const auto &features = vulkan->GetDeviceFeatures().enabled;
		compatible_ = properties.vendorID == 0x5143 && vulkan->InstanceApiVersion() >= VK_API_VERSION_1_2 &&
			vulkan->DeviceApiVersion() >= VK_API_VERSION_1_2 && features.timelineSemaphore.timelineSemaphore &&
			features.standard.shaderStorageImageExtendedFormats && features.standard.shaderStorageImageWriteWithoutFormat &&
			vulkan->LSFGSwapchainCompatible() && (format_ == VK_FORMAT_R8G8B8A8_UNORM || format_ == VK_FORMAT_B8G8R8A8_UNORM) &&
			(vulkan->GetQueueFamilyProperties(vulkan->GetGraphicsQueueFamilyIndex()).queueFlags & VK_QUEUE_COMPUTE_BIT);
		for (VkFormat format : {format_, VK_FORMAT_R8G8B8A8_UNORM}) {
			VkFormatProperties p{};
			vkGetPhysicalDeviceFormatProperties(vulkan->GetCurrentPhysicalDevice(), format, &p);
			compatible_ &= (p.optimalTilingFeatures & (VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT)) ==
				(VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT);
		}
		return count != 0;
	}
	VkResult AcquireNextImage(VulkanContext *vulkan, VkSemaphore semaphore, uint32_t *index) override {
		// Match the standard presenter timeout so a stuck compositor can skip the frame.
		return vkAcquireNextImageKHR(vulkan->GetDevice(), vulkan->GetSwapchain(), 2000000000ULL, semaphore, VK_NULL_HANDLE, index);
	}
	void BeginPresent() override {
		std::scoped_lock lock(frameMutex, pendingMutex_);
		assert(pending_.size() < VulkanContext::MAX_INFLIGHT_FRAMES + 1);
		pending_.push_back(currentFrame);
	}
	void EndPresent() override {
		std::lock_guard lock(pendingMutex_);
		assert(!pending_.empty());
		pending_.pop_front();
	}
	VkResult QueuePresent(VulkanContext *vulkan, VkQueue queue, uint32_t index, VkSemaphore semaphore) override {
		AndroidLSFGFrame frame;
		{
			std::lock_guard lock(pendingMutex_);
			assert(!pending_.empty());
			frame = pending_.front();
		}
		frame.enabled &= AndroidLSFG_IsDLLValid();
		VkSwapchainKHR swapchain = vulkan->GetSwapchain();
		VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
		present.swapchainCount = 1;
		present.pSwapchains = &swapchain;
		present.pImageIndices = &index;
		present.waitSemaphoreCount = 1;
		present.pWaitSemaphores = &semaphore;
		assert(index < images_.size());
		if (frame.targetRate != targetRate_ || std::abs(frame.refreshRate - refreshRate_) > 1.0f) {
			resetRuntime();
			attempted_ = false;
			sequence_ = 0;
			stableFrames_ = 0;
			targetRate_ = frame.targetRate;
			refreshRate_ = frame.refreshRate;
		}
		assert(frame.targetRate == 60 || frame.targetRate == 120);
		const bool refreshSupported = std::isfinite(frame.refreshRate) && std::abs(frame.refreshRate - frame.targetRate) <= 1.0f;
		if (frame.enabled && !refreshSupported && !displayUnsupported_) {
			System_Toast("LSFG requires the selected 60/120 Hz display mode. Check system refresh-rate settings.");
		}
		displayUnsupported_ = frame.enabled && !refreshSupported;
		const bool requested = frame.enabled && frame.eligible && refreshSupported;
		const bool adjacent = sequence_ && frame.sequence == sequence_ + 1 && frame.vblank - vblank_ == (targetRate_ == 120 ? 1 : 2);
		assert(frame.eligible == (frame.ineligibleReason == nullptr));
		if (!compatible_ || !requested) {
			if (sequence_) {
				if (runtime_) lsfg_nx_reset_history(runtime_);
			}
			sequence_ = 0;
			stableFrames_ = 0;
			if (!frame.enabled) {
				resetRuntime();
				attempted_ = false;
			}
			return original(queue, present);
		}
		if (frame.sequence == sequence_) return original(queue, present);
		sequence_ = frame.sequence;
		vblank_ = frame.vblank;
		if (!adjacent) {
			stableFrames_ = 0;
			if (runtime_) lsfg_nx_reset_history(runtime_);
			return original(queue, present);
		}
		// Observe eight real source intervals at half the target display rate.
		if (++stableFrames_ < 8) return original(queue, present);
		if (!runtime_ && !attempted_) {
			attempted_ = true;
			const std::string dll = directory_ + "/Lossless.dll";
			const std::string cache = directory_ + "/lsfg-game-pipeline-cache.bin";
			LsfgNxCreateInfo info{};
			info.instance = vulkan->GetInstance();
			info.physical_device = vulkan->GetCurrentPhysicalDevice();
			info.device = vulkan->GetDevice();
			info.queue = queue;
			info.queue_family_index = vulkan->GetGraphicsQueueFamilyIndex();
			info.get_instance_proc_addr = vkGetInstanceProcAddr;
			info.swapchain = swapchain;
			info.extent = extent_;
			info.swapchain_images = images_.data();
			info.swapchain_image_count = static_cast<uint32_t>(images_.size());
			info.shader_dll_path = dll.c_str();
			info.pipeline_cache_path = cache.c_str();
			info.flow_scale = 0.5f;
			info.performance_mode = true;
			info.generated_frame_count = 1;
			runtime_ = lsfg_nx_create(&info);
			if (!runtime_) {
				System_Toast(std::string("Unable to enable LSFG: ") + lsfg_nx_last_error());
			}
		}
		if (!runtime_) return original(queue, present);
		VkResult result = VK_SUCCESS;
		if (!lsfg_nx_present(runtime_, queue, &present, &result)) {
			System_Toast(std::string("LSFG stopped: ") + lsfg_nx_last_error());
			resetRuntime();
			return original(queue, present);
		}
		if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
			System_Toast("LSFG stopped after a graphics device or display error.");
			resetRuntime();
			return result;
		}
		return result;
	}
	uint32_t GetImageCount() const override { return static_cast<uint32_t>(images_.size()); }
	VkImage GetImage(uint32_t index) const override { return images_.at(index); }
	VkExtent2D GetExtent() const override { return extent_; }
	VkFormat GetFormat() const override { return format_; }
	VkImageLayout GetPresentLayout() const override { return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; }
	bool IsCompatible() const { return compatible_; }

private:
	VkResult original(VkQueue queue, const VkPresentInfoKHR &present) {
		return vkQueuePresentKHR(queue, &present);
	}
	void resetRuntime() {
		lsfg_nx_destroy(runtime_);
		runtime_ = nullptr;
	}
	std::string directory_;
	std::mutex pendingMutex_;
	std::deque<AndroidLSFGFrame> pending_;
	std::vector<VkImage> images_;
	VkExtent2D extent_{};
	VkFormat format_ = VK_FORMAT_UNDEFINED;
	LsfgNxRuntime *runtime_ = nullptr;
	bool compatible_ = false;
	bool attempted_ = false;
	bool displayUnsupported_ = false;
	int targetRate_ = 0;
	float refreshRate_ = 0.0f;
	uint64_t sequence_ = 0;
	int vblank_ = 0;
	unsigned stableFrames_ = 0;
};
}

void AndroidLSFG_SetDLLStatus(const std::string &status) {
	std::lock_guard lock(frameMutex);
	dllStatus = status;
}

std::string AndroidLSFG_GetDLLStatus() {
	std::lock_guard lock(frameMutex);
	return dllStatus;
}

bool AndroidLSFG_IsDLLValid() {
	std::lock_guard lock(frameMutex);
	return dllStatus == "Selected";
}

void AndroidLSFG_SetFrame(const AndroidLSFGFrame &frame) {
	std::lock_guard lock(frameMutex);
	currentFrame = frame;
}

std::unique_ptr<VulkanPresentation> AndroidLSFG_CreatePresentation(VulkanContext *vulkan, const std::string &directory) {
	auto presentation = std::make_unique<GamePresentation>(vulkan, directory);
	if (!presentation->IsCompatible()) return nullptr;
	return presentation;
}
