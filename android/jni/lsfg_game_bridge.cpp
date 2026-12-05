// Android adaptation of NaGaa95/ppsspp-nx 36d14931f058dc0f194447a9f92d4f09ad12f2e9.
/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "lsfg_game_bridge.h"
#include <cassert>

#include "lsfg-vk-backend/lsfgvk.hpp"
#include "lsfg-vk-common/vulkan/command_buffer.hpp"
#include "lsfg-vk-common/vulkan/fence.hpp"
#include "lsfg-vk-common/vulkan/semaphore.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>


namespace {
thread_local std::string lastError;

VkImageMemoryBarrier imageBarrier(VkImage image,
		VkAccessFlags sourceAccess, VkAccessFlags destinationAccess,
		VkImageLayout oldLayout, VkImageLayout newLayout) {
	return {
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
		.srcAccessMask = sourceAccess,
		.dstAccessMask = destinationAccess,
		.oldLayout = oldLayout,
		.newLayout = newLayout,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = image,
		.subresourceRange = {
			.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
			.baseMipLevel = 0,
			.levelCount = 1,
			.baseArrayLayer = 0,
			.layerCount = 1
		}
	};
}

struct FrameSlot {
	explicit FrameSlot(const vk::Vulkan& vulkan)
		: frame(vulkan), intermediate(vulkan), restore(vulkan), completion(vulkan),
			intermediateAcquired(vulkan), acquired(vulkan) {}

	vk::CommandBuffer frame;
	vk::CommandBuffer intermediate;
	vk::CommandBuffer restore;
	vk::Fence completion;
	vk::Semaphore intermediateAcquired;
	vk::Semaphore acquired;
	bool pending{};
};

} // namespace

struct LsfgNxRuntime {
	explicit LsfgNxRuntime(const LsfgNxCreateInfo& info)
		: swapchain(info.swapchain), extent(info.extent), generatedFrameCount(info.generated_frame_count) {
		if (!info.instance || !info.physical_device || !info.device || !info.queue ||
				info.queue_family_index == VK_QUEUE_FAMILY_IGNORED ||
				!info.get_instance_proc_addr || !info.swapchain ||
				!info.swapchain_images || !info.swapchain_image_count ||
				!info.extent.width || !info.extent.height ||
				!info.shader_dll_path || !*info.shader_dll_path ||
				!info.pipeline_cache_path || !*info.pipeline_cache_path)
			throw std::runtime_error("incomplete LSFG create info");
		if (generatedFrameCount != 1 && generatedFrameCount != 2) {
			throw std::runtime_error("LSFG game test requires one or two generated frames");
		}


		swapchainImages.assign(info.swapchain_images,
			info.swapchain_images + info.swapchain_image_count);

		float flowScale = info.flow_scale;
		if (!std::isfinite(flowScale) || flowScale < 0.125F || flowScale > 1.0F)
			flowScale = 0.25F;

		const lsfgvk::backend::BorrowedDevice borrowed{
			.instance = info.instance,
			.physicalDevice = info.physical_device,
			.device = info.device,
			.queueFamilyIndex = info.queue_family_index,
			.queue = info.queue,
			.getInstanceProcAddr = info.get_instance_proc_addr,
			.pipelineCachePath = std::filesystem::path(
				info.pipeline_cache_path)
		};

		backend = std::make_unique<lsfgvk::backend::Instance>(
			borrowed, std::filesystem::path(info.shader_dll_path), false);
		// shortcut: cap the test compute image at 960 pixels, tune after device profiling.
		const float scale = std::min(1.0f, 960.0f / std::max(extent.width, extent.height));
		workExtent = {std::max(32U, static_cast<uint32_t>(extent.width * scale)),
			std::max(32U, static_cast<uint32_t>(extent.height * scale))};
		context = &backend->openLocalContext(
			workExtent.width, workExtent.height,
			false, 1.0F / flowScale, info.performance_mode, generatedFrameCount,
			VK_QUEUE_FAMILY_IGNORED);
		vulkan = &backend->vulkan();

		if (!vulkan->df().AcquireNextImageKHR || !vulkan->df().QueuePresentKHR)
			throw std::runtime_error("swapchain entry points are unavailable");

		blit = reinterpret_cast<PFN_vkCmdBlitImage>(info.get_instance_proc_addr(info.instance, "vkCmdBlitImage"));
		if (!blit) throw std::runtime_error("vkCmdBlitImage unavailable");
		originalImage = std::make_unique<vk::Image>(*vulkan, extent, VK_FORMAT_R8G8B8A8_UNORM,
			VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
		for (size_t i = 0; i < swapchainImages.size(); ++i) ready.emplace_back(*vulkan);
		const size_t slotCount = std::max<size_t>(swapchainImages.size(), 3);
		slots.reserve(slotCount);
		for (size_t i = 0; i < slotCount; ++i)
			slots.emplace_back(*vulkan);
	}

	~LsfgNxRuntime() {
		if (vulkan && vulkan->df().DeviceWaitIdle)
			(void)vulkan->df().DeviceWaitIdle(vulkan->dev());
	}

	LsfgNxRuntime(const LsfgNxRuntime&) = delete;
	LsfgNxRuntime& operator=(const LsfgNxRuntime&) = delete;

	[[nodiscard]] bool handles(VkSwapchainKHR candidate) const {
		return candidate == swapchain;
	}

	void resetHistory() {
		historyValid = false;
		historyWarmup = 2;
	}

	VkResult present(VkQueue queue, const VkPresentInfoKHR& info) {
		if (queue != vulkan->queue())
			throw std::runtime_error("present queue differs from borrowed LSFG queue");
		if (info.swapchainCount != 1 || info.pSwapchains[0] != swapchain)
			throw std::runtime_error("unsupported multi-swapchain presentation");

		const uint32_t originalImageIndex = info.pImageIndices[0];
		if (originalImageIndex >= swapchainImages.size())
			throw std::runtime_error("swapchain image index out of range");

		generatedCount = 0;
		submitted = false;
		FrameSlot& slot = prepareSlot();

		// Seed the previous image without advancing the backend's dispatch phase.
		const size_t sourceIndex = static_cast<size_t>((realFrameIndex + (historyValid ? 1U : 0U)) & 1U);
		const VkImage sourceImage = backend->sourceImage(*context, sourceIndex);

		std::vector<VkSemaphore> applicationWaits;
		if (info.waitSemaphoreCount) {
			applicationWaits.assign(info.pWaitSemaphores,
				info.pWaitSemaphores + info.waitSemaphoreCount);
		}

		slot.frame.begin(*vulkan);
		recordCapture(slot.frame, swapchainImages.at(originalImageIndex), originalImage->handle(), originalInitialized);
		originalInitialized = true;
		recordSource(slot.frame, originalImage->handle(), sourceImage,
			sourceInitialized.at(sourceIndex));

		if (!historyValid) {
			slot.frame.end(*vulkan);
			slot.frame.submit(*vulkan,
				std::move(applicationWaits), VK_NULL_HANDLE, 0,
				{ready.at(originalImageIndex).handle()}, VK_NULL_HANDLE, 0,
				slot.completion.handle());
			submitted = true;
			sourceInitialized.at(sourceIndex) = true;
			slot.pending = true;
			historyValid = true;
			return presentOriginal(
				queue, info, originalImageIndex, ready.at(originalImageIndex).handle(), true);
		}

		backend->recordFrame(*context, slot.frame);

		if (historyWarmup) {
			--historyWarmup;
			slot.frame.end(*vulkan);
			slot.frame.submit(*vulkan, std::move(applicationWaits), VK_NULL_HANDLE, 0, {ready.at(originalImageIndex).handle()}, VK_NULL_HANDLE, 0,
							  slot.completion.handle());
			submitted = true;
			sourceInitialized.at(sourceIndex) = true;
			slot.pending = true;
			++realFrameIndex;
			return presentOriginal(queue, info, originalImageIndex, ready.at(originalImageIndex).handle(), true);
		}

		recordOutput(slot.frame, backend->destinationImage(*context, 0),
			swapchainImages.at(originalImageIndex));
		slot.frame.end(*vulkan);
		slot.frame.submit(*vulkan,
			std::move(applicationWaits), VK_NULL_HANDLE, 0,
			{ready.at(originalImageIndex).handle()}, VK_NULL_HANDLE, 0);
		submitted = true;
		sourceInitialized.at(sourceIndex) = true;

		const VkResult generatedResult = presentGenerated(
			queue, info, originalImageIndex, ready.at(originalImageIndex).handle());
		if (generatedResult != VK_SUCCESS && generatedResult != VK_SUBOPTIMAL_KHR)
			return generatedResult;

		if (generatedFrameCount == 2) {
			uint32_t intermediateImageIndex{};
			const VkResult acquireResult = vulkan->df().AcquireNextImageKHR(
				vulkan->dev(), swapchain, UINT64_MAX,
				slot.intermediateAcquired.handle(), VK_NULL_HANDLE, &intermediateImageIndex);
			if (acquireResult != VK_SUCCESS && acquireResult != VK_SUBOPTIMAL_KHR) {
				return acquireResult;
			}
			if (intermediateImageIndex >= swapchainImages.size()) {
				throw std::runtime_error("acquired generated-frame image index out of range");
			}
			slot.intermediate.begin(*vulkan);
			recordOutput(slot.intermediate, backend->destinationImage(*context, 1),
				swapchainImages.at(intermediateImageIndex));
			slot.intermediate.end(*vulkan);
			slot.intermediate.submit(*vulkan,
				{slot.intermediateAcquired.handle()}, VK_NULL_HANDLE, 0,
				{ready.at(intermediateImageIndex).handle()}, VK_NULL_HANDLE, 0);
			const VkResult secondResult = presentGenerated(
				queue, info, intermediateImageIndex, ready.at(intermediateImageIndex).handle());
			if (secondResult != VK_SUCCESS && secondResult != VK_SUBOPTIMAL_KHR) {
				return secondResult;
			}
		}

		uint32_t restoredImageIndex{};
		const VkResult acquireResult = vulkan->df().AcquireNextImageKHR(
			vulkan->dev(), swapchain, UINT64_MAX,
			slot.acquired.handle(), VK_NULL_HANDLE, &restoredImageIndex);
		if (acquireResult != VK_SUCCESS && acquireResult != VK_SUBOPTIMAL_KHR) {
			return acquireResult;
		}
		if (restoredImageIndex >= swapchainImages.size())
			throw std::runtime_error("acquired original-frame image index out of range");

		slot.restore.begin(*vulkan);
		recordOriginal(slot.restore, originalImage->handle(), swapchainImages.at(restoredImageIndex));
		slot.restore.end(*vulkan);
		slot.restore.submit(*vulkan,
			{slot.acquired.handle()}, VK_NULL_HANDLE, 0,
			{ready.at(restoredImageIndex).handle()}, VK_NULL_HANDLE, 0,
			slot.completion.handle());
		slot.pending = true;

		const VkResult originalResult = presentOriginal(
			queue, info, restoredImageIndex, ready.at(restoredImageIndex).handle(), false);
		generatedCount = generatedFrameCount;
		++realFrameIndex;
		return originalResult;
	}

	uint32_t generatedCount = 0;
	bool submitted = false;
private:
	void copy(const vk::CommandBuffer& command, const std::vector<vk::Barrier>& before,
			std::pair<VkImage, VkImage> images, VkExtent2D sourceExtent, VkExtent2D destinationExtent,
			const std::vector<vk::Barrier>& after) const {
		command.insertBarriers(*vulkan, before);
		VkImageBlit region{};
		region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		region.dstSubresource = region.srcSubresource;
		region.srcOffsets[1] = {static_cast<int32_t>(sourceExtent.width), static_cast<int32_t>(sourceExtent.height), 1};
		region.dstOffsets[1] = {static_cast<int32_t>(destinationExtent.width), static_cast<int32_t>(destinationExtent.height), 1};
		blit(command.handle(), images.first, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
			images.second, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);
		command.insertBarriers(*vulkan, after);
	}
	FrameSlot& prepareSlot() {
		FrameSlot& slot = slots.at(slotCursor++ % slots.size());
		if (slot.pending) {
			if (!slot.completion.wait(*vulkan))
				throw std::runtime_error("timeout waiting for LSFG frame slot");
			slot.pending = false;
		}
		slot.completion.reset(*vulkan);
		return slot;
	}

	void recordCapture(const vk::CommandBuffer& command, VkImage swapchainImage,
			VkImage sourceImage, bool sourceWasInitialized) const {
		copy(command,
			{
				imageBarrier(swapchainImage,
					VK_ACCESS_MEMORY_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
					VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
				imageBarrier(sourceImage,
					sourceWasInitialized ? VK_ACCESS_MEMORY_READ_BIT : 0,
					VK_ACCESS_TRANSFER_WRITE_BIT,
					sourceWasInitialized ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
					VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
			},
			{swapchainImage, sourceImage}, extent, extent,
			{
				imageBarrier(swapchainImage,
					VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT,
					VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR),
				imageBarrier(sourceImage,
					VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
					VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL)
			});
	}

	void recordSource(const vk::CommandBuffer& command, VkImage original, VkImage source, bool initialized) const {
		copy(command, {
			imageBarrier(original, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
				VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
			imageBarrier(source, initialized ? VK_ACCESS_SHADER_READ_BIT : 0, VK_ACCESS_TRANSFER_WRITE_BIT,
				initialized ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)},
			{original, source}, extent, workExtent, {
			imageBarrier(original, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
			imageBarrier(source, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
				VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL)});
	}
	void recordOutput(const vk::CommandBuffer& command, VkImage generatedImage,
			VkImage swapchainImage) const {
		copy(command,
			{
				imageBarrier(generatedImage,
					VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
					VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
				// Acquired images may never have been presented; discard their old contents.
				imageBarrier(swapchainImage,
					0, VK_ACCESS_TRANSFER_WRITE_BIT,
					VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
			},
			{generatedImage, swapchainImage}, workExtent, extent,
			{
				imageBarrier(generatedImage,
					VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
					VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
				imageBarrier(swapchainImage,
					VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT,
					VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
			});
	}

	void recordOriginal(const vk::CommandBuffer& command, VkImage sourceImage,
			VkImage swapchainImage) const {
		copy(command,
			{
				imageBarrier(sourceImage,
					VK_ACCESS_MEMORY_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
					VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
				imageBarrier(swapchainImage,
					0, VK_ACCESS_TRANSFER_WRITE_BIT,
					VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
			},
			{sourceImage, swapchainImage}, extent, extent,
			{
				imageBarrier(sourceImage,
					VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
					VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
				imageBarrier(swapchainImage,
					VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT,
					VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
			});
	}

	VkResult presentGenerated(VkQueue queue, const VkPresentInfoKHR& original,
			uint32_t imageIndex, VkSemaphore waitSemaphore) const {
		VkPresentInfoKHR generated = original;
		generated.waitSemaphoreCount = 1;
		generated.pWaitSemaphores = &waitSemaphore;
		generated.pImageIndices = &imageIndex;
		generated.pResults = nullptr;
		return vulkan->df().QueuePresentKHR(queue, &generated);
	}

	VkResult presentOriginal(VkQueue queue, const VkPresentInfoKHR& original,
			uint32_t imageIndex, VkSemaphore waitSemaphore,
			bool keepNextChain) const {
		VkPresentInfoKHR output = original;
		output.pNext = keepNextChain ? original.pNext : nullptr;
		output.waitSemaphoreCount = 1;
		output.pWaitSemaphores = &waitSemaphore;
		output.pImageIndices = &imageIndex;
		return vulkan->df().QueuePresentKHR(queue, &output);
	}

	VkSwapchainKHR swapchain{};
	VkExtent2D extent{};
	VkExtent2D workExtent{};
	const uint32_t generatedFrameCount;
	PFN_vkCmdBlitImage blit{};
	std::unique_ptr<vk::Image> originalImage;
	bool originalInitialized = false;
	std::vector<vk::Semaphore> ready;
	std::vector<VkImage> swapchainImages;

	std::unique_ptr<lsfgvk::backend::Instance> backend;
	lsfgvk::backend::Context *context{};
	const vk::Vulkan *vulkan{};
	std::vector<FrameSlot> slots;

	std::array<bool, 2> sourceInitialized{false, false};
	uint64_t realFrameIndex{1};
	bool historyValid = false;
	unsigned historyWarmup = 0;
	size_t slotCursor{};
};

extern "C" LsfgNxRuntime *lsfg_nx_create(const LsfgNxCreateInfo *info) {
	lastError.clear();
	if (!info) return nullptr;

	try {
		auto runtime = std::make_unique<LsfgNxRuntime>(*info);
		return runtime.release();
	} catch (const std::exception &error) {
		lastError = error.what();
		return nullptr;
	}
}

extern "C" const char *lsfg_nx_last_error() { return lastError.c_str(); }
extern "C" uint32_t lsfg_nx_generated_count(LsfgNxRuntime *runtime) { return runtime ? runtime->generatedCount : 0; }
extern "C" void lsfg_nx_destroy(LsfgNxRuntime *runtime) {
	delete runtime;
}

extern "C" void lsfg_nx_reset_history(LsfgNxRuntime *runtime) {
	if (runtime) {
		runtime->resetHistory();
	}
}

extern "C" bool lsfg_nx_present(LsfgNxRuntime *runtime, VkQueue queue,
		const VkPresentInfoKHR *presentInfo, VkResult *result) {
	if (!runtime || !presentInfo || !result ||
			presentInfo->swapchainCount != 1 || !presentInfo->pSwapchains ||
			!presentInfo->pImageIndices ||
			!runtime->handles(presentInfo->pSwapchains[0]))
		return false;

	lastError.clear();
	try {
		*result = runtime->present(queue, *presentInfo);
		return true;
	} catch (const std::exception &error) {
		lastError = error.what();
		// Once submitted, the application wait may be consumed; let WSI/device recovery handle it.
		if (!runtime->submitted) return false;
	}

	*result = VK_ERROR_DEVICE_LOST;
	return true;
}
