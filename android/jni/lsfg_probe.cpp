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
#include <chrono>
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

bool Compare(const std::vector<uint8_t> &expected, const std::vector<uint8_t> &actual,
		const std::string &path, const std::string &label, int tolerance, std::string &summary) {
	if (expected.size() != WIDTH * HEIGHT * 4 || actual.size() != expected.size()) {
		throw std::runtime_error("Invalid comparison image size");
	}
	std::ofstream csv(path);
	csv << "x,y,expected_r,expected_g,expected_b,expected_a,actual_r,actual_g,actual_b,actual_a,max_rgb_error\n";
	int maximum = 0;
	uint32_t changed = 0, over = 0, interiorOver = 0, alphaChanged = 0;
	uint32_t worstX = 0, worstY = 0;
	for (size_t i = 0; i < actual.size(); i += 4) {
		int error = 0;
		for (int c = 0; c < 3; ++c) {
			error = std::max(error, std::abs(int(actual[i + c]) - int(expected[i + c])));
		}
		const uint32_t x = (i / 4) % WIDTH, y = (i / 4) / WIDTH;
		if (error > maximum) {
			maximum = error;
			worstX = x;
			worstY = y;
		}
		changed += error != 0;
		over += error > tolerance;
		interiorOver += error > tolerance && x > 0 && y > 0 && x + 1 < WIDTH && y + 1 < HEIGHT;
		alphaChanged += actual[i + 3] != expected[i + 3];
		if (error || actual[i + 3] != expected[i + 3]) {
			csv << x << ',' << y;
			for (int c = 0; c < 4; ++c) { csv << ',' << int(expected[i + c]); }
			for (int c = 0; c < 4; ++c) { csv << ',' << int(actual[i + c]); }
			csv << ',' << error << '\n';
		}
	}
	csv.flush();
	if (!csv) { throw std::runtime_error("Unable to write pixel differences"); }
	const bool passed = maximum <= tolerance && (tolerance != 0 || alphaChanged == 0);
	std::ostringstream text;
	text << label << " maximum RGB error: " << maximum << " / 255 at (" << worstX << ',' << worstY
		<< "); changed pixels: " << changed << "; over " << tolerance << ": " << over
		<< "; interior over threshold: " << interiorOver << "; alpha changes: " << alphaChanged
		<< (tolerance ? "; INFO (visual diagnostic)" : (passed ? "; PASS" : "; FAILED"));
	summary = text.str();
	return passed;
}

std::string Run(const std::string &dll, const std::string &directory, int outputs) {
	if (outputs != 1 && outputs != 2) {
		throw std::runtime_error("Output count must be one or two");
	}
	std::ofstream journal(directory + "/native-report.txt");
	if (!journal) { throw std::runtime_error("Unable to create native report"); }
	std::ostringstream report;
	const auto started = std::chrono::steady_clock::now();
	auto note = [&](const std::string &text) {
		report << text << '\n';
		journal << text << std::endl;
		if (!journal) { throw std::runtime_error("Unable to flush native report"); }
	};
	auto stage = [&](const std::string &text) {
		const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
		note("[LSFG-call] " + std::to_string(elapsed) + " ms: " + text);
	};
	bool failed = false;
	stage("Validate DLL FP32 resources");
	lsfgvk::backend::validateShaderResources(lsfgvk::backend::extractResourcesFromDLL(dll), false);
	stage("DLL validated; create Vulkan instance");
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
	if (physical) {
		note(std::string("Selected GPU: ") + properties.deviceName + "; driver: " + std::to_string(properties.driverVersion));
	}
	if (!physical || properties.apiVersion < VK_API_VERSION_1_2) {
		throw std::runtime_error("This probe requires an Adreno GPU with Vulkan 1.2");
	}
	VkPhysicalDeviceVulkan12Features supported12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
	VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
	supported.pNext = &supported12;
	vkGetPhysicalDeviceFeatures2(physical, &supported);
	note("Supported timelineSemaphore: " + std::to_string(supported12.timelineSemaphore) +
		"; storage extended formats: " + std::to_string(supported.features.shaderStorageImageExtendedFormats) +
		"; storage write without format: " + std::to_string(supported.features.shaderStorageImageWriteWithoutFormat));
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
		vkGetInstanceProcAddr, std::nullopt, false};
	stage("Device created; load shaders and pipelines");
	lsfgvk::backend::Instance backend(borrowed, dll, false);
	stage("Backend initialized");
	const auto &vulkan = backend.vulkan();
	const auto previous = Image(0);
	const auto next = Image(48);
	Save(directory + "/source-0.rgba", previous);
	Save(directory + "/source-1.rgba", next);
	std::vector<uint8_t> result(previous.size());
	std::ostringstream deviceInfoText;
	deviceInfoText << "GPU: " << properties.deviceName << "\nDriver: " << properties.driverVersion
		<< "\nVendor ID: " << properties.vendorID << "; device ID: " << properties.deviceID
		<< "\nVulkan: " << VK_VERSION_MAJOR(properties.apiVersion) << '.' << VK_VERSION_MINOR(properties.apiVersion)
		<< '.' << VK_VERSION_PATCH(properties.apiVersion) << "; compute queue family: " << family
		<< "\nEnabled: timelineSemaphore, shaderStorageImageExtendedFormats, shaderStorageImageWriteWithoutFormat; FP32"
		<< "\nshaderStorageImageReadWithoutFormat: " << enabled.shaderStorageImageReadWithoutFormat
		<< "\nCompute size: 512 x 256; generated outputs: " << outputs
		<< "\nFlow scale: 0.5; inverse flow scale: 2; performance mode: true; history frames: 3"
		<< "\nNX call sequence: seed slot 1 without dispatch; current slots 0,1,0,1"
		<< "\nImage differences are diagnostics; invocation requires intact uploads and completed outputs.";
	note(deviceInfoText.str());
	// Source readbacks check upload integrity; generated pixels are visual diagnostics.
	for (int pair = 0; pair < 2; ++pair) {
		const std::string pairName = pair ? "motion" : "identity";
		stage(pairName + ": create context");
		auto &context = backend.openLocalContext(WIDTH, HEIGHT, false, 2.0f, true, outputs);
		vk::Buffer readback(vulkan, result.data(), result.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {WIDTH, HEIGHT, 1};
		std::array<bool, 2> initialized{};
		// NX seeds slot 1 without dispatch, then updates only the current slot.
		for (int frame = -1; frame < 4; ++frame) {
			const int slot = frame < 0 ? 1 : frame % 2;
			stage(pairName + (frame < 0 ? ": seed history" : ": record frame " + std::to_string(frame)) +
				"; current source slot " + std::to_string(slot));
			const auto &current = pair && frame == 3 ? next : previous;
			vk::Buffer upload(vulkan, current.data(), current.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
			vk::CommandBuffer commands(vulkan);
			commands.begin(vulkan);
			const VkImage sourceImage = backend.sourceImage(context, slot);
			auto before = Barrier(sourceImage, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
			if (!initialized[slot]) {
				before.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
				before.srcAccessMask = 0;
			}
			vkCmdPipelineBarrier(commands.handle(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				0, 0, nullptr, 0, nullptr, 1, &before);
			vkCmdCopyBufferToImage(commands.handle(), upload.handle(), sourceImage, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
			const auto after = Barrier(sourceImage, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
			vkCmdPipelineBarrier(commands.handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
				0, 0, nullptr, 0, nullptr, 1, &after);
			if (frame >= 0) {
				backend.recordFrame(context, commands);
			}
			commands.end(vulkan);
			vk::Fence fence(vulkan);
			commands.submit(vulkan, {}, VK_NULL_HANDLE, 0, {}, VK_NULL_HANDLE, 0, fence.handle());
			stage(pairName + (frame < 0 ? ": submitted history seed" : ": submitted frame " + std::to_string(frame)));
			if (!fence.wait(vulkan, 10000000000ULL)) {
				// Keep submitted resources alive until the queue has stopped using them.
				stage(pairName + ": compute fence timeout; waiting for device idle");
				vkDeviceWaitIdle(owner.device);
				throw std::runtime_error("Compute fence timed out after 10 seconds");
			}
			initialized[slot] = true;
		}
		stage(pairName + ": frames completed");
		auto downloadImage = [&](VkImage image, const std::string &name) {
			stage("Readback " + name);
			vk::CommandBuffer download(vulkan);
			download.begin(vulkan);
			const auto barrier = Barrier(image, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
			vkCmdPipelineBarrier(download.handle(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				0, 0, nullptr, 0, nullptr, 1, &barrier);
			vkCmdCopyImageToBuffer(download.handle(), image, VK_IMAGE_LAYOUT_GENERAL, readback.handle(), 1, &copy);
			VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
			host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			vkCmdPipelineBarrier(download.handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
				0, 1, &host, 0, nullptr, 0, nullptr);
			download.end(vulkan);
			vk::Fence fence(vulkan);
			download.submit(vulkan, {}, VK_NULL_HANDLE, 0, {}, VK_NULL_HANDLE, 0, fence.handle());
			if (!fence.wait(vulkan, 10000000000ULL)) {
				stage(name + ": readback fence timeout; waiting for device idle");
				vkDeviceWaitIdle(owner.device);
				throw std::runtime_error("Readback fence timed out after 10 seconds");
			}
			readback.read(vulkan, result.data(), result.size());
			Save(directory + "/" + name + ".rgba", result);
			stage("Saved " + name);
		};
		std::vector<uint8_t> firstOutput;
		for (int output = 0; output < outputs; ++output) {
			const std::string name = pairName + "-" + std::to_string(output);
			downloadImage(backend.destinationImage(context, output), name);
			if (pair && output) {
				bool different = false;
				for (size_t i = 0; i < result.size(); ++i) {
					if (i % 4 != 3 && result[i] != firstOutput[i]) {
						different = true;
						break;
					}
				}
				note(different ? "INFO: motion outputs are different" : "INFO: motion outputs are identical");
			}
			firstOutput = result;
			if (!pair) {
				std::string summary;
				Compare(previous, result, directory + "/" + name + ".csv", name, 8, summary);
				note(summary);
			}
		}
		for (int source = 0; source < 2; ++source) {
			const std::string name = pairName + "-source-" + std::to_string(source);
			downloadImage(backend.sourceImage(context, source), name);
			std::string summary;
			failed |= !Compare(pair && source ? next : previous, result, directory + "/" + name + ".csv", name, 0, summary);
			note(summary);
		}
		stage(pairName + ": close context");
		backend.closeContext(context);
	}
	note("Compute completed. Inspect motion images for interpolation quality.");
	note(failed ? "FAILED: source upload integrity; all available outputs collected" :
		"PASS: LSFG invocation; source uploads, compute fences and requested outputs verified");
	note("Game presentation and Adaptive have not been tested.");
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
	std::string folder;
	try {
		folder = String(env, directory);
		return env->NewStringUTF(Run(String(env, dll), folder, outputs).c_str());
	} catch (const std::exception &e) {
		const std::string failure = std::string("FAILED: ") + e.what();
		if (!folder.empty()) {
			std::ofstream journal(folder + "/native-report.txt", std::ios::app);
			journal << failure << std::endl;
		}
		return env->NewStringUTF(failure.c_str());
	}
}
