#include "xfl_folder_writer.h"

#include "xfl_content.h"

#include "../data/document.h"
#include "../util/safe_file.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fla {

namespace fs = std::filesystem;

bool XFLFolderWriter::writeFile(const std::string& path, const void* data, size_t size)
{
    std::ofstream stream(fs::u8path(path), std::ios::binary);
    if (!stream)
    {
        _errorString = "Failed to open for writing: " + path;
        return false;
    }

    if (size > 0)
        stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));

    // Closing writes what is still buffered, so only then is it known that
    // everything went out.
    stream.close();
    if (!stream || !commitFile(path))
    {
        _errorString = "Failed to write: " + path + ". The disk may be full.";
        return false;
    }

    return true;
}

bool XFLFolderWriter::write(const Document& document, const std::string& directory,
    const std::string& projectName)
{
    _errorString.clear();
    _unsupported.clear();

    const fs::path root = fs::u8path(directory);

    std::string name = projectName;
    if (name.empty())
        name = root.filename().u8string();
    if (name.empty())
        name = "Untitled";

    std::vector<XFLEntry> entries;
    if (!XFLContent::build(document, name, entries, _unsupported, _errorString))
        return false;

    std::error_code error;
    fs::create_directories(root, error);
    if (error)
    {
        _errorString = "Failed to create directory " + directory + ": " + error.message();
        return false;
    }

    // Every file is written beside the one it replaces, and only when all of
    // them are complete do they take their places, DOMDocument.xml last: a
    // save that fails leaves the project as it was.
    std::vector<std::string> targets;
    const auto abandon = [&targets]() {
        std::error_code ignored;
        for (const std::string& target : targets)
            fs::remove(fs::u8path(target + ".saving"), ignored);
        return false;
    };
    for (const XFLEntry& entry : entries)
    {
        const fs::path path = root / fs::u8path(entry.path);

        fs::create_directories(path.parent_path(), error);
        if (error)
        {
            _errorString = "Failed to create " + path.parent_path().u8string() + ": " + error.message();
            return abandon();
        }

        targets.push_back(path.u8string());
        const std::string temporary = targets.back() + ".saving";
        const bool ok = entry.isBinary()
            ? writeFile(temporary, entry.binary->data(), entry.binary->size())
            : writeFile(temporary, entry.text.data(), entry.text.size());

        if (!ok)
            return abandon();
    }
    std::stable_partition(targets.begin(), targets.end(), [](const std::string& target) {
        return fs::u8path(target).filename() != "DOMDocument.xml";
    });
    for (const std::string& target : targets)
    {
        if (!replaceFile(target + ".saving", target, _errorString))
            return abandon();
    }

    return true;
}

} // namespace fla
