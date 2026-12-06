/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "dll_reader.hpp"
#include "verified_shaders.hpp"
#include "Common/Crypto/sha256.h"
#include "lsfg-vk-common/helpers/errors.hpp"

#include <ios>
#include <unordered_map>
#include <filesystem>
#include <algorithm>
#include <iostream>
#include <optional>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <utility>
#include <vector>
#include <array>
#include <span>
#include <cstring>
#include <memory>
#include <type_traits>

using namespace lsfgvk;
using namespace lsfgvk::backend;

namespace {
    /// DOS file header
    struct DOSHeader {
        uint16_t magic; // 0x5A4D
        std::array<uint16_t, 29> pad;
        int32_t pe_offset; // file offset
    };

    /// PE header
    struct PEHeader {
        uint32_t signature; // "PE\0\0"
        std::array<uint16_t, 1> pad1;
        uint16_t sect_count;
        std::array<uint16_t, 6> pad2;
        uint16_t opt_hdr_size;
        std::array<uint16_t, 1> pad3;
    };

    /// (partial!) PE optional header
    struct PEOptionalHeader {
        uint16_t magic; // 0x20B
        std::array<uint16_t, 63> pad4;
        std::pair<uint32_t, uint32_t> resource_table; // file offset/size
    };

    /// Section header
    struct SectionHeader {
        std::array<uint16_t, 4> pad1;
        uint32_t vsize; // virtual
        uint32_t vaddress;
        uint32_t fsize; // raw
        uint32_t foffset;
        std::array<uint16_t, 8> pad2;
    };

    /// Resource directory
    struct ResourceDirectory {
        std::array<uint16_t, 6> pad;
        uint16_t name_count;
        uint16_t id_count;
    };

    /// Resource directory entry
    struct ResourceDirectoryEntry {
        uint32_t id;
        uint32_t offset; // high bit = directory
    };

    /// Resource data entry
    struct ResourceDataEntry {
        uint32_t offset;
        uint32_t size;
        std::array<uint32_t, 2> pad;
    };
}

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-container"
#endif
namespace {
    /// Safely cast a vector to a pointer of type T
    template<typename T>
    std::unique_ptr<std::remove_const_t<T>> safe_cast(const std::vector<uint8_t>& data, size_t offset) {
        const size_t end = offset + sizeof(T);
        if (end > data.size() || end < offset)
            throw ls::error("buffer overflow/underflow during safe cast");
        auto value = std::make_unique<std::remove_const_t<T>>();
        std::memcpy(value.get(), data.data() + offset, sizeof(T));
        return value;
    }

    /// Safely cast a vector to a span of T
    template<typename T>
    std::vector<std::remove_const_t<T>> span_cast(const std::vector<uint8_t>& data, size_t offset, size_t count) {
        if (count > data.size() / sizeof(T))
            throw ls::error("resource entry count is too large");
        const size_t end = offset + (count * sizeof(T));
        if (end > data.size() || end < offset)
            throw ls::error("buffer overflow/underflow during safe cast");
        std::vector<std::remove_const_t<T>> values(count);
        if (count)
            std::memcpy(values.data(), data.data() + offset, count * sizeof(T));
        return values;
    }
}
#ifdef __clang__
#pragma clang diagnostic pop
#endif

std::unordered_map<uint32_t, std::vector<uint8_t>> backend::extractResourcesFromDLL(
        const std::filesystem::path& dll) {
    std::ifstream file(dll, std::ios::binary | std::ios::ate);
    if (!file.is_open())
        throw ls::error("failed to open dll file");

    const std::streamsize size = static_cast<std::streamsize>(file.tellg());
    if (size < 64 || size > 32 * 1024 * 1024)
        throw ls::error("DLL must be between 64 bytes and 32 MiB");
    file.seekg(0, std::ios::beg);

    std::vector<uint8_t> data(static_cast<size_t>(size));
    if (!file.read(reinterpret_cast<char*>(data.data()), size))
        throw ls::error("failed to read dll file");

    // parse dos header
    size_t fileOffset = 0;
    const auto dosHdr = safe_cast<const DOSHeader>(data, 0);
    if (dosHdr->magic != 0x5A4D)
        throw ls::error("dos header magic number is incorrect");

    // parse pe header
    fileOffset += static_cast<size_t>(dosHdr->pe_offset);
    const auto peHdr = safe_cast<const PEHeader>(data, fileOffset);
    if (peHdr->signature != 0x00004550)
        throw ls::error("pe header signature is incorrect");

    // parse optional pe header
    fileOffset += sizeof(PEHeader);
    if (peHdr->opt_hdr_size < sizeof(PEOptionalHeader))
        throw ls::error("optional PE header is too short");
    const auto peOptHdr = safe_cast<const PEOptionalHeader>(data, fileOffset);
    if (peOptHdr->magic != 0x20B)
        throw ls::error("pe format is not PE32+");
    uint32_t directoryCount;
    std::memcpy(&directoryCount, data.data() + fileOffset + 108, sizeof(directoryCount));
    if (directoryCount < 3)
        throw ls::error("PE header has no resource data directory");
    const auto& [rsrc_rva, rsrc_size] = peOptHdr->resource_table;

    // locate section containing resources
    std::optional<size_t> rsrc_offset;
    fileOffset += peHdr->opt_hdr_size;
    const auto sectHdrs = span_cast<const SectionHeader>(data, fileOffset, peHdr->sect_count);
    for (const auto& sectHdr : sectHdrs) {
        if (rsrc_rva < sectHdr.vaddress || rsrc_rva - sectHdr.vaddress >= sectHdr.fsize)
            continue;

        if (rsrc_size > sectHdr.fsize - (rsrc_rva - sectHdr.vaddress) ||
                sectHdr.foffset > data.size() || sectHdr.fsize > data.size() - sectHdr.foffset)
            throw ls::error("resource section exceeds raw section or file");

        rsrc_offset.emplace((rsrc_rva - sectHdr.vaddress) + sectHdr.foffset);
        break;
    }
    if (!rsrc_offset)
        throw ls::error("unable to locate resource section");

    auto resourceOffset = [&](size_t relative, size_t length) {
        if (relative > rsrc_size || length > rsrc_size - relative)
            throw ls::error("resource entry exceeds resource section");
        return rsrc_offset.value() + relative;
    };

    // parse resource directory
    fileOffset = rsrc_offset.value();
    const auto rsrcDir = safe_cast<const ResourceDirectory>(data, resourceOffset(0, sizeof(ResourceDirectory)));
    if (rsrcDir->id_count < 1)
        throw ls::error("resource directory does not have enough entries");

    // find resource table with data type
    std::optional<size_t> rsrc_tbl_offset;
    fileOffset = rsrc_offset.value() + sizeof(ResourceDirectory);
    const auto rsrcDirEntries = span_cast<const ResourceDirectoryEntry>(
        data, resourceOffset(sizeof(ResourceDirectory),
            (rsrcDir->name_count + rsrcDir->id_count) * sizeof(ResourceDirectoryEntry)),
        rsrcDir->name_count + rsrcDir->id_count);
    for (const auto& rsrcDirEntry : rsrcDirEntries) {
        if (rsrcDirEntry.id != 10) // RT_RCDATA
            continue;
        if ((rsrcDirEntry.offset & 0x80000000) == 0)
            throw ls::error("expected resource directory, found data entry");

        rsrc_tbl_offset.emplace(rsrcDirEntry.offset & 0x7FFFFFFF);
    }
    if (!rsrc_tbl_offset)
        throw ls::error("unabele to locate RT_RCDATA directory");

    // parse data type resource directory
    fileOffset = resourceOffset(rsrc_tbl_offset.value(), sizeof(ResourceDirectory));
    const auto rsrcTbl = safe_cast<const ResourceDirectory>(data, fileOffset);
    if (rsrcTbl->id_count < 1)
        throw ls::error("RT_RCDATA directory does not have enough entries");

    // collect all resources
    fileOffset += sizeof(ResourceDirectory);
    const auto rsrcTblEntries = span_cast<const ResourceDirectoryEntry>(
        data, resourceOffset(fileOffset - rsrc_offset.value(),
            (rsrcTbl->name_count + rsrcTbl->id_count) * sizeof(ResourceDirectoryEntry)),
        rsrcTbl->name_count + rsrcTbl->id_count);
    std::unordered_map<uint32_t, std::vector<uint8_t>> resources;
    size_t extracted = 0;
    for (const auto& rsrcTblEntry : rsrcTblEntries) {
        if (rsrcTblEntry.id & 0x80000000)
            continue;
        if ((rsrcTblEntry.offset & 0x80000000) == 0)
            throw ls::error("expected resource directory, found data entry");

        // skip over language directory
        fileOffset = resourceOffset(rsrcTblEntry.offset & 0x7FFFFFFF, sizeof(ResourceDirectory));
        const auto langDir = safe_cast<const ResourceDirectory>(data, fileOffset);
        if (langDir->id_count < 1)
            throw ls::error("Incorrect language directory");

        fileOffset += sizeof(ResourceDirectory);
        const auto langDirEntry = safe_cast<const ResourceDirectoryEntry>(data,
            resourceOffset(fileOffset - rsrc_offset.value(), sizeof(ResourceDirectoryEntry)));
        if ((langDirEntry->offset & 0x80000000) != 0)
            throw ls::error("expected resource data entry, but found directory");

        // parse resource data entry
        fileOffset = resourceOffset(langDirEntry->offset & 0x7FFFFFFF, sizeof(ResourceDataEntry));
        const auto entry = safe_cast<const ResourceDataEntry>(data, fileOffset);
        if (entry->offset < rsrc_rva)
            throw ls::error("resource data entry points outside resource section");

        // extract resource
        fileOffset = resourceOffset(entry->offset - rsrc_rva, entry->size);
        if (entry->size > 32 * 1024 * 1024 - extracted)
            throw ls::error("extracted resources exceed 32 MiB");
        extracted += entry->size;
        std::vector<uint8_t> resource(entry->size);
        if (fileOffset + entry->size > data.size())
            throw ls::error("resource data entry points outside file");
        if (entry->size)
            std::copy_n(data.data() + fileOffset, entry->size, resource.data());
        if (!resources.emplace(rsrcTblEntry.id, std::move(resource)).second)
            throw ls::error("duplicate resource identifier");
    }

    return resources;
}

void backend::validateShaderResources(
        const std::unordered_map<uint32_t, std::vector<uint8_t>>& resources, bool fp16) {
    auto validate = [&](uint32_t id) {
        auto it = resources.find(id);
        if (it == resources.end())
            throw ls::error("missing LSFG shader resource " + std::to_string(id));
        const auto& shader = it->second;
        auto word = [&](size_t offset) {
            uint32_t value;
            std::memcpy(&value, shader.data() + offset, sizeof(value));
            return value;
        };
        if (shader.size() < 20 || shader.size() % 4 || word(0) != 0x07230203 ||
                word(4) < 0x10000 || word(4) > 0x10600 || !word(12) || word(16))
            throw ls::error("invalid SPIR-V header in resource " + std::to_string(id));
        bool compute = false;
        for (size_t offset = 20; offset < shader.size();) {
            const uint32_t instruction = word(offset);
            const size_t words = instruction >> 16;
            if (!words || words > (shader.size() - offset) / 4)
                throw ls::error("invalid SPIR-V instruction in resource " + std::to_string(id));
            if ((instruction & 0xFFFF) == 15 && words >= 4 && word(offset + 4) == 5)
                compute = true;
            offset += words * 4;
        }
        if (!compute)
            throw ls::error("shader has no compute entry point");
    };
    const uint32_t base = fp16 ? 49 : 98;
    for (uint32_t shader = 256; shader <= 278; ++shader) {
        validate(base + shader);
        if (shader != 256)
            validate(base + shader + 23);
    }

    // shortcut: require offline-verified shader bytes until runtime SPIR-V validation and interface reflection are available.
    if (fp16) {
        throw ls::error("Only the verified 3.2.2 FP32 shaders are accepted by this probe");
    }
    size_t fingerprint = 0;
    for (uint32_t id = 354; id <= 399; ++id) {
        if (id == 377) {
            continue;
        }
        const auto& shader = resources.at(id);
        sha256_context context;
        uint8_t digest[32];
        sha256_starts(&context);
        sha256_update(&context, shader.data(), static_cast<uint32_t>(shader.size()));
        sha256_finish(&context, digest);
        std::string hash;
        constexpr char hex[] = "0123456789abcdef";
        for (uint8_t byte : digest) {
            hash += hex[byte >> 4];
            hash += hex[byte & 15];
        }
        if (hash != kVerifiedFp32ShaderSHA256.at(fingerprint++)) {
            throw ls::error("Unverified shader resource " + std::to_string(id) +
                "; this probe requires the offline-verified 3.2.2 FP32 shader set");
        }
    }
}
