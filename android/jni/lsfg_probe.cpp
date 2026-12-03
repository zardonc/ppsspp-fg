// Copyright (c) 2012- PPSSPP Project.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 3.0 or later versions.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.

#include <jni.h>
#include <vulkan/vulkan.h>
#include "extraction/dll_reader.hpp"
#include "lsfg-vk-backend/lsfgvk.hpp"
#include "lsfg-vk-common/vulkan/buffer.hpp"
#include "lsfg-vk-common/vulkan/command_buffer.hpp"
#include "lsfg-vk-common/vulkan/fence.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace {
constexpr uint32_t WIDTH = 512;
constexpr uint32_t HEIGHT = 256;

void Check(VkResult result, const char *operation) {
	if (result != VK_SUCCESS) {
		throw std::runtime_error(std::string(operation) + ": VkResult " + std::to_string(result));
	}
}

std::string String(JNIEnv *env, jstring value) {
	const char *chars = env->GetStringUTFChars(value, nullptr);
	if (!chars) {
		throw std::runtime_error("Unable to read Java string");
	}
	std::string result(chars);
	env->ReleaseStringUTFChars(value, chars);
	return result;
}

struct Device {
	VkInstance instance = VK_NULL_HANDLE;
	VkDevice device = VK_NULL_HANDLE;
	~Device() {
		if (device) {
			vkDeviceWaitIdle(device);
			vkDestroyDevice(device, nullptr);
		}
		if (instance) {
			vkDestroyInstance(instance, nullptr);
		}
	}
};

VkImageMemoryBarrier Barrier(VkImage image, VkAccessFlags source, VkAccessFlags dest) {
	VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
	barrier.srcAccessMask = source;
	barrier.dstAccessMask = dest;
	barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
	barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = image;
	barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	return barrier;
}

void Save(const std::string &path, const std::vector<uint8_t> &pixels) {
	std::ofstream file(path, std::ios::binary);
	file.write(reinterpret_cast<const char *>(pixels.data()), pixels.size());
	if (!file) {
		throw std::runtime_error("Unable to write test image");
	}
}

std::vector<uint8_t> Image(int shift) {
	std::vector<uint8_t> pixels(WIDTH * HEIGHT * 4);
	for (uint32_t y = 0; y < HEIGHT; ++y) {
		for (uint32_t x = 0; x < WIDTH; ++x) {
			const size_t offset = (y * WIDTH + x) * 4;
			const bool box = x >= 180 + shift && x < 280 + shift && y >= 80 && y < 180;
			pixels[offset] = box ? 240 : 32;
			pixels[offset + 1] = box ? 80 : 64 + (x % 64);
			pixels[offset + 2] = box ? 40 : 96 + (y % 64);
			pixels[offset + 3] = 255;
		}
	}
	return pixels;
}

std::string Run(const std::string &dll, const std::string &directory, int outputs) {
	if (outputs != 1 && outputs != 2) {
		throw std::runtime_error("Output count must be one or two");
	}
	lsfgvk::backend::validateShaderResources(lsfgvk::backend::extractResourcesFromDLL(dll), false);
	Device owner;
	VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
	app.pApplicationName = "PPSSPP ARM64 LSFG probe";
	app.apiVersion = VK_API_VERSION_1_2;
	VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	instanceInfo.pApplicationInfo = &app;
	Check(vkCreateInstance(&instanceInfo, nullptr, &owner.instance), "Create Vulkan 1.2 instance");
	uint32_t count = 0;
	Check(vkEnumeratePhysicalDevices(owner.instance, &count, nullptr), "Enumerate devices");
	std::vector<VkPhysicalDevice> devices(count);
	Check(vkEnumeratePhysicalDevices(owner.instance, &count, devices.data()), "Read devices");
	VkPhysicalDevice physical = VK_NULL_HANDLE;
	VkPhysicalDeviceProperties properties{};
	for (auto candidate : devices) {
		vkGetPhysicalDeviceProperties(candidate, &properties);
		if (properties.vendorID == 0x5143) {
			physical = candidate;
			break;
		}
	}
	if (!physical || properties.apiVersion < VK_API_VERSION_1_2) {
		throw std::runtime_error("This probe requires an Adreno GPU with Vulkan 1.2");
	}
	VkPhysicalDeviceVulkan12Features supported12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
	VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
	supported.pNext = &supported12;
	vkGetPhysicalDeviceFeatures2(physical, &supported);
	if (!supported12.timelineSemaphore || !supported.features.shaderStorageImageExtendedFormats ||
			!supported.features.shaderStorageImageWriteWithoutFormat) {
		throw std::runtime_error("Missing timeline semaphore, extended storage-image formats or storage writes without format");
	}
	for (auto format : {VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT}) {
		VkFormatProperties formatProperties{};
		vkGetPhysicalDeviceFormatProperties(physical, format, &formatProperties);
		constexpr VkFormatFeatureFlags required = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
			VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
			VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
		if ((formatProperties.optimalTilingFeatures & required) != required) {
			throw std::runtime_error("Required image format features unavailable: " + std::to_string(format));
		}
	}
	vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
	std::vector<VkQueueFamilyProperties> families(count);
	vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
	uint32_t family = 0;
	while (family < count && !(families[family].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
		++family;
	}
	if (family == count) {
		throw std::runtime_error("No compute queue");
	}
	const float priority = 1.0f;
	VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
	queueInfo.queueFamilyIndex = family;
	queueInfo.queueCount = 1;
	queueInfo.pQueuePriorities = &priority;
	VkPhysicalDeviceVulkan12Features enabled12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
	enabled12.timelineSemaphore = VK_TRUE;
	VkPhysicalDeviceFeatures enabled{};
	enabled.shaderStorageImageExtendedFormats = VK_TRUE;
	enabled.shaderStorageImageReadWithoutFormat = supported.features.shaderStorageImageReadWithoutFormat;
	enabled.shaderStorageImageWriteWithoutFormat = supported.features.shaderStorageImageWriteWithoutFormat;
	VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
	deviceInfo.pNext = &enabled12;
	deviceInfo.queueCreateInfoCount = 1;
	deviceInfo.pQueueCreateInfos = &queueInfo;
	deviceInfo.pEnabledFeatures = &enabled;
	Check(vkCreateDevice(physical, &deviceInfo, nullptr, &owner.device), "Create device");
	VkQueue queue;
	vkGetDeviceQueue(owner.device, family, 0, &queue);
	lsfgvk::backend::BorrowedDevice borrowed{owner.instance, physical, owner.device, family, queue,
		vkGetInstanceProcAddr, std::nullopt};
	lsfgvk::backend::Instance backend(borrowed, dll, false);
	const auto &vulkan = backend.vulkan();
	const auto previous = Image(0);
	const auto next = Image(48);
	Save(directory + "/source-0.rgba", previous);
	Save(directory + "/source-1.rgba", next);
	std::vector<uint8_t> result(previous.size());
	std::ostringstream report;
	report << "GPU: " << properties.deviceName << "\nDriver: " << properties.driverVersion
		<< "\nVulkan: " << VK_VERSION_MAJOR(properties.apiVersion) << '.' << VK_VERSION_MINOR(properties.apiVersion)
		<< "\nEnabled: timelineSemaphore, shaderStorageImageExtendedFormats; FP32\n"
		<< "Compute size: 512 x 256; generated outputs: " << outputs << "\n";
	// Identity first catches missing uploads, invalid layouts and incorrect shader interfaces.
	for (int pair = 0; pair < 2; ++pair) {
		auto &context = backend.openLocalContext(WIDTH, HEIGHT, false, 2.0f, true, outputs);
		vk::Buffer source0(vulkan, previous.data(), previous.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
		vk::Buffer readback(vulkan, result.data(), result.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {WIDTH, HEIGHT, 1};
		// Alpha/Beta use three temporal slots; seed all of them before evaluating the pair.
		for (int frame = 0; frame < 4; ++frame) {
			const auto &second = pair && frame == 3 ? next : previous;
			vk::Buffer source1(vulkan, second.data(), second.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
			vk::CommandBuffer commands(vulkan);
			commands.begin(vulkan);
			std::array before{Barrier(backend.sourceImage(context, 0), VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT),
				Barrier(backend.sourceImage(context, 1), VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT)};
			if (!frame) {
				for (auto &barrier : before) {
					barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
					barrier.srcAccessMask = 0;
				}
			}
			vkCmdPipelineBarrier(commands.handle(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				0, 0, nullptr, 0, nullptr, before.size(), before.data());
			vkCmdCopyBufferToImage(commands.handle(), source0.handle(), backend.sourceImage(context, 0), VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
			vkCmdCopyBufferToImage(commands.handle(), source1.handle(), backend.sourceImage(context, 1), VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
			const std::array after{Barrier(backend.sourceImage(context, 0), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT),
				Barrier(backend.sourceImage(context, 1), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT)};
			vkCmdPipelineBarrier(commands.handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
				0, 0, nullptr, 0, nullptr, after.size(), after.data());
			backend.recordFrame(context, commands);
			commands.end(vulkan);
			vk::Fence fence(vulkan);
			commands.submit(vulkan, {}, VK_NULL_HANDLE, 0, {}, VK_NULL_HANDLE, 0, fence.handle());
			if (!fence.wait(vulkan, 10000000000ULL)) {
				// Keep submitted resources alive until the queue has stopped using them.
				vkDeviceWaitIdle(owner.device);
				throw std::runtime_error("Compute fence timed out after 10 seconds");
			}
		}
		std::vector<uint8_t> firstOutput;
		for (int output = 0; output < outputs; ++output) {
			vk::CommandBuffer download(vulkan);
			download.begin(vulkan);
			const auto barrier = Barrier(backend.destinationImage(context, output), VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
			vkCmdPipelineBarrier(download.handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				0, 0, nullptr, 0, nullptr, 1, &barrier);
			vkCmdCopyImageToBuffer(download.handle(), backend.destinationImage(context, output), VK_IMAGE_LAYOUT_GENERAL, readback.handle(), 1, &copy);
			VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
			host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			vkCmdPipelineBarrier(download.handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
				0, 1, &host, 0, nullptr, 0, nullptr);
			download.end(vulkan);
			download.submit(vulkan);
			readback.read(vulkan, result.data(), result.size());
			Save(directory + "/" + (pair ? "motion-" : "identity-") + std::to_string(output) + ".rgba", result);
			if (pair && output) {
				bool different = false;
				for (size_t i = 0; i < result.size(); ++i) {
					if (i % 4 != 3 && result[i] != firstOutput[i]) {
						different = true;
						break;
					}
				}
				if (!different) {
					throw std::runtime_error("The two generated motion images are identical; ×3 check failed");
				}
			}
			firstOutput = result;
			if (!pair) {
				int maxError = 0;
				for (size_t i = 0; i < result.size(); ++i) {
					if (i % 4 != 3) {
						maxError = std::max(maxError, std::abs(int(result[i]) - int(previous[i])));
					}
				}
				report << "Identity output " << output << " maximum RGB error: " << maxError << " / 255\n";
				if (maxError > 8) {
					throw std::runtime_error(report.str() + "Identity check failed; inspect exported images");
				}
			}
		}
		backend.closeContext(context);
	}
	report << "Compute completed. Inspect motion images for interpolation quality.\n"
		<< "Game presentation and Adaptive have not been tested.\n";
	return report.str();
}
}

extern "C" JNIEXPORT jstring JNICALL Java_org_ppsspp_ppsspp_LsfgTestActivity_validateDLL(
		JNIEnv *env, jclass, jstring path) {
	try {
		auto resources = lsfgvk::backend::extractResourcesFromDLL(String(env, path));
		lsfgvk::backend::validateShaderResources(resources, false);
		return env->NewStringUTF(("Verified 3.2.2 FP32 shader set: " + std::to_string(resources.size()) + " resources").c_str());
	} catch (const std::exception &e) {
		env->ThrowNew(env->FindClass("java/io/IOException"), e.what());
		return nullptr;
	}
}

extern "C" JNIEXPORT jstring JNICALL Java_org_ppsspp_ppsspp_LsfgTestActivity_runProbe(
		JNIEnv *env, jclass, jstring dll, jstring directory, jint outputs) {
	try {
		return env->NewStringUTF(Run(String(env, dll), String(env, directory), outputs).c_str());
	} catch (const std::exception &e) {
		return env->NewStringUTF((std::string("FAILED: ") + e.what()).c_str());
	}
}
