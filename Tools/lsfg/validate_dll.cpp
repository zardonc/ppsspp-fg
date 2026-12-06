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
#include <iostream>

int main(int argc, char **argv) {
	try {
		if (argc != 2) {
			return 2;
		}
		auto resources = lsfgvk::backend::extractResourcesFromDLL(argv[1]);
		lsfgvk::backend::validateShaderResources(resources, false);
		std::cout << "FP32 registry compatible: " << resources.size() << " resources\n";
		return 0;
	} catch (const std::exception &e) {
		std::cerr << e.what() << '\n';
		return 1;
	}
}
