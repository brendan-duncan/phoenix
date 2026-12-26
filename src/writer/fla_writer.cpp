#include "fla_writer.h"

#include "xfl_content.h"

#include "../data/document.h"
#include "../data/lazy_bytes.h"
#include "../util/safe_file.h"
#include "../util/zip_archive.h"
#include "../util/zip_writer.h"

#include <filesystem>

namespace fla {

bool FLAWriter::write(const Document& document, const std::string& filePath)
{
    _errorString.clear();
    _unsupported.clear();

    // A zipped .fla carries the .xfl marker too, named after the file, as
    // FLA files usually do.
    std::vector<XFLEntry> entries;
    const std::string projectName = std::filesystem::u8path(filePath).stem().u8string();
    if (!XFLContent::build(document, projectName, entries, _unsupported, _errorString))
        return false;

    // Written beside the target and moved over it once complete, so a save
    // that fails part way leaves the old file untouched.
    const std::string temporary = filePath + ".saving";
    const auto abandon = [&](const std::string& message) {
        std::error_code ignored;
        std::filesystem::remove(std::filesystem::u8path(temporary), ignored);
        _errorString = message;
        return false;
    };

    ZipWriter zip;
    if (!zip.open(temporary))
    {
        _errorString = zip.errorString();
        return false;
    }

    for (const XFLEntry& entry : entries)
    {
        const bool ok = entry.isBinary()
            ? zip.addFile(entry.path, *entry.binary)
            : zip.addFile(entry.path, entry.text);

        if (!ok)
        {
            const std::string message = zip.errorString();
            zip.close();
            return abandon(message);
        }
    }

    if (!zip.close())
        return abandon(zip.errorString());
    if (!commitFile(temporary))
        return abandon("Failed to write " + filePath + ". The disk may be full.");

    // What this document, or another, still reads from the file about to go is
    // found again in the new one by its content; anything else is read first.
    {
        ZipArchive written;
        if (!written.open(temporary))
            return abandon("The document could not be read back after writing it. Nothing was saved.");
        LazyBytes::keepFrom(samePath(filePath), [&written](const ByteLocation& at) {
            return written.findContent(at.crc, at.size) != nullptr;
        });
    }
    return replaceFile(temporary, filePath, _errorString);
}

} // namespace fla
