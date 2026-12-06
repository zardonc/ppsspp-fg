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
// Verified Lossless Scaling 3.2.2 FP32 resources, not shader source or binaries.
#pragma once
#include <array>

inline constexpr std::array<const char *, 45> kVerifiedFp32ShaderSHA256 = {
	"a48155860e7c23420dbf36f3d4253cf2db3650dd75b6b3859db0a13a7e3a9b43", // Resource 354
	"f81a7aa8d4996550c1d0c55cfb55755129d79d1e8915f64bd7ad6fc8102af4e3", // Resource 355
	"8cae7c23395550c2619c458862c95ad1e3c0d6a7d2cacbe155823be8122e403c", // Resource 356
	"d15412f0525166162ada5e84cf54679c07dd686c354a3fa894f88c2eaffee7b6", // Resource 357
	"56298b74ca1af84235d632821b206f7eb5acaf9d8df9f3803392e9ca9e236eb1", // Resource 358
	"a2e42a4bc8ed63858c94f0105691d1f7126ef7c9d38a197bc13369608f6d0e07", // Resource 359
	"e5be6fd4f39f89f6e6234a642d1267514990071235d2554078af297288c468d3", // Resource 360
	"98828ae86ae4b1f9b49d1d68a243459fd90717402808db811a7db910539bda49", // Resource 361
	"4fbe797dce965a4affb3c0686399b50617e80ac1b97313e48777ef67f979ccab", // Resource 362
	"23a1f1bd56fd02b776c3b9967ad7f0c8f7704b5ea660c59776c2dfece4c412fb", // Resource 363
	"627d30c611f7cffd86b96f5df4aabf871c8c04881168529055637dea4bafb304", // Resource 364
	"2de895f4e0430836b18ac5324941827d75dcd160bad5015d0023fa58397610ae", // Resource 365
	"d4653f24d5efc331752ba93e944e450023f328293f8dcf6abe4407c7423a57ef", // Resource 366
	"603e80ec4dcaf2c437c2287433053c407c3ae699b4fd7d5368714358e0c66e93", // Resource 367
	"2d3cee9f80cd1ea327d06420217de6fca82796ae8cf86f2c448441080bc40d61", // Resource 368
	"61969234e9ab5e732faf8300f780a8bb4c4e0bfc3830cd7feb83abf51aa55f72", // Resource 369
	"9dbadc36a6e7c2963c82b6b5e325e344158511cbffb617bcb1ccdbe0b7d308c3", // Resource 370
	"116a07b39f8af8759cddfa0fcfad875d7ab5cc3e6cf7b3d1bec5b0f73e942232", // Resource 371
	"f7e03b8bb5ea2bc6e7c72193e3f95b702f3672563b867f0e168734cf884f7e1b", // Resource 372
	"6fb11eb57435ee13388a41be043587b1b82e3d5b3181b1f22e610292859c221e", // Resource 373
	"be15684ad68a3da1cb389c6162c624316d85c8fce36953325209cf8458129d72", // Resource 374
	"80283e7718c565981b96cdc99bb8e8a4f376600ae05bfeeda23905aa6b3a643d", // Resource 375
	"0bff45293eba2c9edd9d6e767c32298885021171b49437e56dda36ee359ca74d", // Resource 376
	"41491212604e64d702e584d5d8c039cbc67c4a910c3b15560b50c2d59b92ebbd", // Resource 378
	"85ebd4f1300764aec66ae4929259ea663420c04c6af611436266f6eb8616707e", // Resource 379
	"822282b38de007462b98603c24dd95e2356962e2a9d8ae8886327bc699557f5b", // Resource 380
	"ce433150a3785f5dc8cb5f9313c94a73e22b606a8462ccf5ca68cf016defe90a", // Resource 381
	"92fa463947457271b735f8107f75cb41c386ebe1f9677754231893a37247424d", // Resource 382
	"506c6dca1e09cb08654f5be92c3145634be9bb91203af26de9d91898a89b4c2f", // Resource 383
	"29ebdc63bded9d8f65770c5e4cc54fb3f430cf88a5315dbc757c62a6ddea5c72", // Resource 384
	"65abc99f3441636437300ee8d12f54a13763cc372627f1cee1237942f8f10d38", // Resource 385
	"9855a089e8ea1732628c7416f4d14aadaa4b60eeb50eda51e493d17b648e9d82", // Resource 386
	"39e70d38e735fe52c000d2ffe8b3858bfe6197ca3748ecd8ff139fb5f6d17bd0", // Resource 387
	"f196e486395e17061e2d98eb96d8a562e4588156d848bada06ef02f5a9014fd0", // Resource 388
	"de861dd2781f2c2e84d72072501962eb290be5545ee8d062f34c1b9eb79e2642", // Resource 389
	"8cb5f1799de38559be24d3f6aba455be8fcb62173225fbd19e27ea5e7ff38fcd", // Resource 390
	"acdcf2aaf10cd8b79529da45a4deae39f1dd95e1ee15944b1c49d8f354a30f8d", // Resource 391
	"4891da0acc90b896eb62744a6b1debd9401ab51f93e9cddbedf5dab66ef5ef6c", // Resource 392
	"b99ed2fb66dd59a04b2ed17630ef1b4395371505d7583eb474515edbb9bf8369", // Resource 393
	"71a5a348ccc303a78d0c0b814bf7ea6b93baa8092756ffec070ad76fc03bd438", // Resource 394
	"1f34782600a4e33943ee59be7f0435311755eb02f8c9ae7569ca00f2533a9ad5", // Resource 395
	"c321dc41a33941c87e6fb44a85b3cc64c362fbde5dea5e288e7ba1780384d42b", // Resource 396
	"1a84cb843e1c4b6dd60c21fd7406384bfd5946ef2b118bf58cd89e80b6b56e43", // Resource 397
	"384bc524f57541fb2510cad93861b578e46ebb6ffedd794da2d31605ac494e1e", // Resource 398
	"6f8cbc9c79d23603cbc85046600f63987c75b11b2aac949a934565060cbda037", // Resource 399
};
