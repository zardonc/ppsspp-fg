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

#include "extraction/dll_reader.hpp"

#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

static void Require(bool ok, const char *message) {
	if (!ok) {
		throw std::runtime_error(message);
	}
}

int main(int argc, char **argv) {
	try {
		Require(argc == 2 || argc == 3, "Pass a temporary fixture path and optionally the verified DLL");
		std::vector<uint8_t> bytes(512);
		auto put = [&](size_t offset, uint32_t value, size_t count = 4) {
			std::memcpy(bytes.data() + offset, &value, count);
		};
		put(0, 0x5A4D, 2);
		put(60, 64);
		put(64, 0x4550);
		put(70, 1, 2);
		put(84, 144, 2);
		put(88, 0x20B, 2);
		put(196, 3);
		put(216, 0x1000);
		put(220, 128);
		put(240, 128);
		put(244, 0x1000);
		put(248, 128);
		put(252, 320);
		put(334, 1, 2);
		put(336, 10);
		put(340, 0x80000018);
		put(358, 1, 2);
		put(360, 354);
		put(364, 0x80000030);
		put(382, 1, 2);
		put(384, 1033);
		put(388, 72);
		put(392, 0x1060);
		put(396, 4);
		put(416, 0x07230203);
		auto write = [&]() {
			std::ofstream out(argv[1], std::ios::binary);
			out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
			Require(static_cast<bool>(out), "Fixture write failed");
		};
		write();
		auto resources = lsfgvk::backend::extractResourcesFromDLL(argv[1]);
		Require(resources.size() == 1 && resources.at(354).size() == 4,
			"A valid PE with only RCDATA must be accepted");
		std::vector<uint8_t> shader(36);
		const uint32_t words[] = {0x07230203, 0x10000, 0, 2, 0, 0x0004000F, 5, 1, 0};
		std::memcpy(shader.data(), words, sizeof(words));
		std::unordered_map<uint32_t, std::vector<uint8_t>> registry;
		for (uint32_t id = 354; id <= 376; ++id) { registry.emplace(id, shader); }
		for (uint32_t id = 378; id <= 399; ++id) { registry.emplace(id, shader); }
		bool incompleteModule = false;
		try {
			lsfgvk::backend::validateShaderResources(registry, false);
		} catch (const std::exception &) { incompleteModule = true; }
		Require(incompleteModule, "Entry-point declarations without executable functions must be rejected");
		bool invalidShader = false;
		registry.at(354)[22] = 0;
		try {
			lsfgvk::backend::validateShaderResources(registry, false);
		} catch (const std::exception &) { invalidShader = true; }
		Require(invalidShader, "Zero-length shader instruction must be rejected");
		registry.at(354) = shader;
		registry.erase(378);
		invalidShader = false;
		try {
			lsfgvk::backend::validateShaderResources(registry, false);
		} catch (const std::exception &) { invalidShader = true; }
		Require(invalidShader, "Missing performance shader must be rejected");
		auto reject = [&]() {
			write();
			bool failed = false;
			try {
				lsfgvk::backend::extractResourcesFromDLL(argv[1]);
			} catch (const std::exception &) {
				failed = true;
			}
			Require(failed, "Malformed resource must be rejected");
		};
		put(396, 40);  // Payload crosses the declared resource range, but stays inside the file.
		reject();
		put(396, 4);
		put(364, 0x80000090);  // Directory inside file but outside the resource range.
		reject();
		put(364, 0x80000030);
		put(60, 0xFFFFFFFF);
		reject();
		bytes.resize(63);
		reject();
		if (argc == 3) {
			auto verified = lsfgvk::backend::extractResourcesFromDLL(argv[2]);
			lsfgvk::backend::validateShaderResources(verified, false);
			verified.at(354)[8] ^= 1;  // Change the generator ID without breaking SPIR-V framing.
			bool changedModule = false;
			try {
				lsfgvk::backend::validateShaderResources(verified, false);
			} catch (const std::exception &) { changedModule = true; }
			Require(changedModule, "Changed shader bytes must not replace the verified set");
		}
		std::cout << "DLL extraction self-check passed\n";
		return 0;
	} catch (const std::exception &e) {
		std::cerr << e.what() << '\n';
		return 1;
	}
}
