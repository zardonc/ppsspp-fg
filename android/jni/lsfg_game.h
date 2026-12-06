// Copyright (c) 2012- PPSSPP Project.
// SPDX-License-Identifier: GPL-3.0-or-later
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 3.0 or later.
// This program is distributed without any warranty; see the GNU General
// Public License for details. See ext/lsfg-vk/LICENSE.md.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

class VulkanContext;
class VulkanPresentation;

struct AndroidLSFGFrame {
	bool enabled = false;
	bool eligible = false;
	uint64_t sequence = 0;
	int vblank = 0;
	float refreshRate = 0.0f;
	int targetRate = 120;
	const char *ineligibleReason = "no-frame-metadata";
	int displayFramerateMode = 0;
};

void AndroidLSFG_SetFrame(const AndroidLSFGFrame &frame);
void AndroidLSFG_RequestDisplayRate();
void AndroidLSFG_SelectDLL();
void AndroidLSFG_SetDLLStatus(const std::string &status);
std::string AndroidLSFG_GetDLLStatus();
bool AndroidLSFG_IsDLLValid();
std::unique_ptr<VulkanPresentation> AndroidLSFG_CreatePresentation(VulkanContext *vulkan, const std::string &directory);
