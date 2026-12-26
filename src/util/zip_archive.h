#pragma once

#include <string>
#include <vector>
#include <cstdint>

struct ZipFileEntry
{
    std::string filename;
    uint64_t compressed_size;
    uint64_t uncompressed_size;
    uint16_t compression_method;
    uint32_t crc32;
    uint64_t local_header_offset;
};

class ZipArchive
{
public:
    ZipArchive();

    ~ZipArchive();

    bool open(const std::string& filepath);

    void close();

    const std::vector<ZipFileEntry>& getEntries() const;

    bool extractFile(const ZipFileEntry& entry, std::vector<uint8_t>& output);

    bool extractFile(const std::string& filename, std::vector<uint8_t>& output);

    /// The entry of that name, or null; found by index, not by a scan.
    const ZipFileEntry* find(const std::string& filename) const;

    /// An entry holding bytes of this checksum and size, or null.
    const ZipFileEntry* findContent(uint32_t crc32, uint64_t size) const;

    /// Whether the disk gives what the archive stores for an entry, however
    /// damaged that is: false when the file cannot be opened or read.
    bool reachable(const ZipFileEntry& entry) const;

private:
    class Impl;
    Impl* pImpl;
};
