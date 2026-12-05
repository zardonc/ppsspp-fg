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

extern const char *PPSSPP_GIT_VERSION;

#include <android/log.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <deque>
#include <mutex>
#include <vector>
#include <time.h>

namespace {
std::mutex frameMutex;
AndroidLSFGFrame currentFrame;
std::string currentStatus = "Select Vulkan; import Lossless.dll with Frame Gen Test";

class GamePresentation : public VulkanPresentation {
public:
	GamePresentation(VulkanContext *vulkan, const std::string &directory) : directory_(directory) {
		report_ = std::fopen((directory + "/lsfg-game.log").c_str(), "a");
		note("session", PPSSPP_GIT_VERSION);
		Recreate(vulkan);
	}
	~GamePresentation() override {
		lsfg_nx_destroy(runtime_);
		if (report_) std::fclose(report_);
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
		lastGateLog_ = 0.0;
		extent_ = vulkan->GetRealSwapchainExtent();
		format_ = vulkan->GetRealSwapchainFormat();
		uint32_t count = 0;
		if (vkGetSwapchainImagesKHR(vulkan->GetDevice(), vulkan->GetSwapchain(), &count, nullptr) != VK_SUCCESS) return false;
		images_.resize(count);
		if (vkGetSwapchainImagesKHR(vulkan->GetDevice(), vulkan->GetSwapchain(), &count, images_.data()) != VK_SUCCESS) return false;
		images_.resize(count);
		const auto &properties = vulkan->GetPhysicalDeviceProperties().properties;
		const auto &features = vulkan->GetDeviceFeatures().enabled;
		char details[240];
		std::snprintf(details, sizeof(details), "%ux%u format=%d images=%u API=%u driver=%u queue=%d timeline=%u storageExtended=%u storageWrite=%u",
			extent_.width, extent_.height, format_, count, properties.apiVersion, properties.driverVersion,
			vulkan->GetGraphicsQueueFamilyIndex(), features.timelineSemaphore.timelineSemaphore,
			features.standard.shaderStorageImageExtendedFormats, features.standard.shaderStorageImageWriteWithoutFormat);
		note("capabilities", details);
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
		note("swapchain", properties.deviceName);
		note(compatible_ ? "available" : "fallback", compatible_ ? "Adreno SDR FIFO; compute capped at 960 pixels" : "Unsupported device/features/format/transfer usage");
		return count != 0;
	}
	VkResult AcquireNextImage(VulkanContext *vulkan, VkSemaphore semaphore, uint32_t *index) override {
		return vkAcquireNextImageKHR(vulkan->GetDevice(), vulkan->GetSwapchain(), UINT64_MAX, semaphore, VK_NULL_HANDLE, index);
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
		VkSwapchainKHR swapchain = vulkan->GetSwapchain();
		VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
		present.swapchainCount = 1;
		present.pSwapchains = &swapchain;
		present.pImageIndices = &index;
		present.waitSemaphoreCount = 1;
		present.pWaitSemaphores = &semaphore;
		assert(index < images_.size());
		if (frame.multiplier != multiplier_ || std::abs(frame.refreshRate - refreshRate_) > 1.0f) {
			resetRuntime();
			attempted_ = false;
			sequence_ = 0;
			stableFrames_ = 0;
			sourceFrames_ = generatedFrames_ = originalFrames_ = 0;
			multiplier_ = frame.multiplier;
			refreshRate_ = frame.refreshRate;
			lastGateLog_ = 0.0;
			char mode[80];
			std::snprintf(mode, sizeof(mode), "multiplier=%d refresh=%.1f", multiplier_, refreshRate_);
			note("mode", mode);
		}
		const bool refreshSupported = (frame.multiplier == 2 && frame.refreshRate >= 59.0f && frame.refreshRate <= 61.0f) ||
			(frame.multiplier == 3 && frame.refreshRate >= 89.0f);
		if (frame.enabled && !refreshSupported && !displayUnsupported_) {
			note("fallback", "Supported modes: x2 at 60 Hz, x3 at 90 Hz or higher; select Default framerate mode");
		}
		displayUnsupported_ = frame.enabled && !refreshSupported;
		const bool requested = frame.enabled && frame.eligible && refreshSupported;
		const bool adjacent = sequence_ && frame.sequence == sequence_ + 1 && frame.vblank - vblank_ == 2;
		assert(frame.eligible == (frame.ineligibleReason == nullptr));
		const char *gate = "ready";
		if (!compatible_) {
			gate = "unsupported-device";
		} else if (!frame.enabled) {
			gate = "disabled";
		} else if (!refreshSupported) {
			gate = "unsupported-refresh-rate";
		} else if (!frame.eligible) {
			gate = frame.ineligibleReason;
		} else if (frame.sequence == sequence_) {
			gate = "duplicate-present";
		} else if (!adjacent) {
			gate = "source-not-stable-30fps";
		} else if (stableFrames_ < 7) {
			gate = "warming-up";
		} else if (attempted_ && !runtime_) {
			gate = "initialization-failed";
		}
		noteGate(gate, frame);
		if (!compatible_ || !requested) {
			if (sequence_) {
				note("history-reset", "Disabled, menu, paused, fast forward, duplicate render or display mode");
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
			if (stableFrames_) note("history-reset", "Source discontinuity or source rate outside 30 FPS");
			stableFrames_ = 0;
			if (runtime_) lsfg_nx_reset_history(runtime_);
			return original(queue, present);
		}
		// Observe eight real 30 FPS frame intervals before producing extra presents.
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
			assert(multiplier_ == 2 || multiplier_ == 3);
			info.generated_frame_count = static_cast<uint32_t>(multiplier_ - 1);
			char details[120];
			std::snprintf(details, sizeof(details), "NX local context, FP32, flow scale 0.5, outputs=%u", info.generated_frame_count);
			note("initializing", details);
			runtime_ = lsfg_nx_create(&info);
			note(runtime_ ? "initialized" : "fallback", runtime_ ? "NX seed slot 1, current slots 0/1" : lsfg_nx_last_error());
		}
		if (!runtime_) return original(queue, present);
		VkResult result = VK_SUCCESS;
		if (!lsfg_nx_present(runtime_, queue, &present, &result)) {
			note("fallback", lsfg_nx_last_error());
			resetRuntime();
			return original(queue, present);
		}
		if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
			note("WSI/device-error", (std::to_string(result) + " " + lsfg_nx_last_error()).c_str());
			resetRuntime();
			return result;
		}
		++sourceFrames_;
		const uint32_t generated = lsfg_nx_generated_count(runtime_);
		assert(generated <= static_cast<uint32_t>(multiplier_ - 1));
		generatedFrames_ += generated;
		if (sourceFrames_ <= 12 || sourceFrames_ % 120 == 0) {
			char counters[180];
			std::snprintf(counters, sizeof(counters), "multiplier=%d sequence=%llu vblank=%d sources=%llu generated=%llu originals=%llu", multiplier_,
				static_cast<unsigned long long>(sequence_), vblank_, static_cast<unsigned long long>(sourceFrames_),
				static_cast<unsigned long long>(generatedFrames_), static_cast<unsigned long long>(originalFrames_ + sourceFrames_));
			note("present", counters);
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
		++originalFrames_;
		return vkQueuePresentKHR(queue, &present);
	}
	void resetRuntime() {
		if (runtime_) note("stopped", "Runtime released after device idle");
		lsfg_nx_destroy(runtime_);
		runtime_ = nullptr;
	}
	void noteGate(const char *reason, const AndroidLSFGFrame &frame) {
		timespec now{};
		clock_gettime(CLOCK_MONOTONIC, &now);
		const double seconds = now.tv_sec + now.tv_nsec / 1e9;
		const double elapsed = seconds - lastGateLog_;
		if (elapsed < 1.0 || (gateReason_ == reason && elapsed < 5.0)) {
			return;
		}
		lastGateLog_ = seconds;
		gateReason_ = reason;
		char details[400];
		std::snprintf(details, sizeof(details),
			"reason=%s enabled=%d eligible=%d eligibility=%s multiplier=%d refresh=%.1f display-request=%d sequence=%llu previous=%llu vblank=%d delta=%d stable=%u attempted=%d runtime=%d",
			reason, frame.enabled, frame.eligible, frame.ineligibleReason ? frame.ineligibleReason : "ready",
			frame.multiplier, frame.refreshRate, frame.displayFramerateMode,
			static_cast<unsigned long long>(frame.sequence), static_cast<unsigned long long>(sequence_),
			frame.vblank, frame.vblank - vblank_, stableFrames_, attempted_, runtime_ != nullptr);
		note("gate", details);
	}
	void note(const char *event, const char *message) {
		{
			std::lock_guard lock(frameMutex);
			currentStatus = std::string(event) + ": " + message + "; generated=" + std::to_string(generatedFrames_);
		}
		__android_log_print(ANDROID_LOG_INFO, "PPSSPP-LSFG", "%s: %s", event, message);
		if (report_) {
			timespec now{};
			clock_gettime(CLOCK_MONOTONIC, &now);
			std::fprintf(report_, "%.3f %s: %s\n", now.tv_sec + now.tv_nsec / 1e9, event, message);
			std::fflush(report_);
		}
	}
	std::string directory_;
	FILE *report_ = nullptr;
	std::mutex pendingMutex_;
	std::deque<AndroidLSFGFrame> pending_;
	std::vector<VkImage> images_;
	VkExtent2D extent_{};
	VkFormat format_ = VK_FORMAT_UNDEFINED;
	LsfgNxRuntime *runtime_ = nullptr;
	bool compatible_ = false;
	bool attempted_ = false;
	bool displayUnsupported_ = false;
	double lastGateLog_ = 0.0;
	std::string gateReason_;
	int multiplier_ = 0;
	float refreshRate_ = 0.0f;
	uint64_t sequence_ = 0;
	int vblank_ = 0;
	unsigned stableFrames_ = 0;
	uint64_t sourceFrames_ = 0;
	uint64_t generatedFrames_ = 0;
	uint64_t originalFrames_ = 0;
};
}

void AndroidLSFG_SetFrame(const AndroidLSFGFrame &frame) {
	std::lock_guard lock(frameMutex);
	currentFrame = frame;
}

std::string AndroidLSFG_GetStatus() {
	std::lock_guard lock(frameMutex);
	return currentStatus;
}

std::unique_ptr<VulkanPresentation> AndroidLSFG_CreatePresentation(VulkanContext *vulkan, const std::string &directory) {
	auto presentation = std::make_unique<GamePresentation>(vulkan, directory);
	if (!presentation->IsCompatible()) return nullptr;
	return presentation;
}
