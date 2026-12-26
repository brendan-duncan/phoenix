#include "zip_reader.h"
#include "../util/safe_file.h"
#include "../util/zip_archive.h"
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <cstring>

namespace fs = std::filesystem;

ZipReader::ZipReader()
    : _zipArchive()
    , _isOpen(false)
    , _isDirectory(false)
{}

ZipReader::~ZipReader()
{
    close();
}

bool ZipReader::open(const std::string& zipFilePath)
{
    close();

    fs::path filePath = fs::u8path(zipFilePath);

    // An XFL folder opened by one of its files: DOMDocument.xml, or the .xfl
    // marker file named after the document.
    if (filePath.extension() == ".xml" || filePath.extension() == ".xfl")
    {
        if (!fs::exists(filePath) || !fs::is_regular_file(filePath))
        {
            _errorString = "File does not exist: " + zipFilePath;
            return false;
        }
        // Use the directory containing the XML file as the path
        filePath = filePath.parent_path();
        std::cout << "Opening XML file directly, using directory: " << filePath.u8string() << std::endl;
    }

    if (!fs::exists(filePath))
    {
        _errorString = "Zip file does not exist: " + filePath.u8string();
        return false;
    }

    _isDirectory = fs::is_directory(filePath);

    if (_isDirectory)
    {
        fs::path domDocPath = filePath / "DOMDocument.xml";
        if (!fs::exists(domDocPath))
        {
            _errorString = "Specified path is a directory but does not contain DOMDocument.xml: " + filePath.u8string();
            return false;
        }

        _path = filePath.u8string();
        _isOpen = true;
        return true;
    }

    // Open zip file using libzip
    int error = 0;
    _zipArchive = std::make_shared<ZipArchive>();
    if (!_zipArchive->open(filePath.u8string()))
    {
        _errorString = "Failed to open zip file: " + filePath.u8string();
        _zipArchive.reset();
        return false;
    }

    _path = filePath.u8string();
    _isOpen = true;

    return true;
}

void ZipReader::openMemory(std::map<std::string, std::vector<uint8_t>> files)
{
    close();
    _memory = std::move(files);
    _isMemory = true;
    _isOpen = true;
}

void ZipReader::close()
{
    _zipArchive.reset();
    _media.reset();
    _isOpen = false;
    _isDirectory = false;
    _isMemory = false;
    _memory.clear();
}

bool ZipReader::isOpen() const
{
    return _isOpen && (_zipArchive || _isDirectory || _isMemory);
}

std::vector<std::string> ZipReader::getFileList() const
{
    std::vector<std::string> fileList;

    if (!isOpen())
    {
        return fileList;
    }

    if (_isMemory)
    {
        for (const auto& entry : _memory)
            fileList.push_back(entry.first);
        return fileList;
    }

    if (_isDirectory)
    {
        // If it's a directory, return the list of files in that directory
        try
        {
            for (const auto& entry : fs::directory_iterator(fs::u8path(_path)))
            {
                if (fs::is_regular_file(entry))
                {
                    fileList.push_back(entry.path().filename().u8string());
                }
            }
        }
        catch (const std::exception& e)
        {
            // Return empty list on error
        }
        return fileList;
    }

    for (const auto& entry : _zipArchive->getEntries())
    {
        // Skip directories (entries ending with '/')
        if (!entry.filename.empty() && entry.filename.back() != '/')
        {
            fileList.push_back(entry.filename);
        }
    }

    return fileList;
}

std::vector<uint8_t> ZipReader::readFile(const std::string& fileName) const
{
    if (!isOpen())
    {
        return std::vector<uint8_t>();
    }

    if (_isMemory)
    {
        const auto found = _memory.find(fileName);
        return found != _memory.end() ? found->second : std::vector<uint8_t>();
    }

    if (_isDirectory)
    {
        // Read from filesystem
        if (!withinFolder(fileName))
        {
            return std::vector<uint8_t>();
        }
        fs::path filePath = fs::u8path(_path) / fs::u8path(fileName);

        std::ifstream file(filePath, std::ios::binary | std::ios::ate);
        if (!file.is_open())
        {
            return std::vector<uint8_t>();
        }

        std::streamsize size = file.tellg();
        file.seekg(0, std::ios::beg);
        if (size <= 0)
        {
            return std::vector<uint8_t>();
        }

        std::vector<uint8_t> buffer(static_cast<size_t>(size));
        if (!file.read(reinterpret_cast<char*>(buffer.data()), size))
        {
            return std::vector<uint8_t>();
        }

        return buffer;
    }

    std::vector<uint8_t> buffer;
    if (!_zipArchive->extractFile(_root + fileName, buffer))
    {
        return std::vector<uint8_t>();
    }

    return buffer;
}

std::string ZipReader::readTextFile(const std::string& fileName) const
{
    std::vector<uint8_t> data = readFile(fileName);
    return std::string(reinterpret_cast<const char*>(data.data()), data.size());
}

bool ZipReader::withinFolder(const std::string& fileName)
{
    // A name from the document (an href) may not climb out of its folder.
    const fs::path name = fs::u8path(fileName);
    if (name.empty() || name.has_root_name() || name.has_root_directory())
        return false;
    for (const fs::path& part : name)
    {
        if (part == "..")
            return false;
    }
    return true;
}

bool ZipReader::containsFile(const std::string& fileName) const
{
    if (!isOpen())
        return false;

    if (_isMemory)
        return _memory.count(fileName) != 0;

    if (_isDirectory)
    {
        if (!withinFolder(fileName))
            return false;
        fs::path filePath = fs::u8path(_path) / fs::u8path(fileName);
        std::error_code ignored;
        return fs::is_regular_file(filePath, ignored);
    }

    return _zipArchive->find(_root + fileName) != nullptr;
}

namespace {

/// The archive a document's media are read from while it is open. The file may
/// be replaced meanwhile, by saving the document over itself above all, so it
/// is looked at again whenever it is not the one last read.
class MediaSource
{
public:
    MediaSource(std::shared_ptr<ZipArchive> archive, const std::string& path)
        : _archive(std::move(archive))
        , _path(fs::u8path(path))
        , _stamp(stamp())
        , _openedAs(_stamp)
    {}

    /// The entry called \a name when the document opened, by its checksum and
    /// size once the file has changed: a save may have renamed it. False when
    /// it is not there any more.
    bool read(const std::string& name, uint32_t crc32, uint64_t size, std::vector<uint8_t>& out)
    {
        std::lock_guard<std::mutex> lock(_mutex);
        const Stamp now = stamp();
        if (!now.exists)
            return false;
        if (now == _openedAs && now == _stamp)
        {
            if (_archive->extractFile(name, out))
                return true;
            // What a damaged document never could give is not there to lose:
            // it is empty, and a save may leave it out. A disk that does not
            // answer is another matter.
            out.clear();
            const ZipFileEntry* entry = _archive->find(name);
            return !entry || _archive->reachable(*entry);
        }
        if (!(now == _stamp))
        {
            auto changed = std::make_shared<ZipArchive>();
            if (!changed->open(_path.u8string()))
                return false;
            _archive = std::move(changed);
            _stamp = now;
        }
        const ZipFileEntry* entry = _archive->findContent(crc32, size);
        return entry && _archive->extractFile(*entry, out);
    }

private:
    struct Stamp
    {
        bool exists = false;
        uintmax_t size = 0;
        fs::file_time_type time;
        bool operator==(const Stamp& o) const { return exists == o.exists && size == o.size && time == o.time; }
    };

    Stamp stamp() const
    {
        std::error_code error;
        Stamp result;
        result.size = fs::file_size(_path, error);
        if (error)
            return Stamp();
        result.time = fs::last_write_time(_path, error);
        result.exists = !error;
        return result;
    }

    std::mutex _mutex;
    std::shared_ptr<ZipArchive> _archive;
    const fs::path _path;
    /// The file as _archive has it, and as the document opened it.
    Stamp _stamp;
    const Stamp _openedAs;
};

} // namespace

fla::LazyBytes ZipReader::lazyFile(const std::string& fileName) const
{
    if (!isOpen() || _isMemory || _isDirectory || !_zipArchive)
        return fla::LazyBytes(readFile(fileName));
    const std::string name = _root + fileName;
    const ZipFileEntry* entry = _zipArchive->find(name);
    if (!entry)
        return fla::LazyBytes();
    auto location = std::make_shared<fla::ByteLocation>();
    location->path = fla::samePath(_path);
    location->size = entry->uncompressed_size;
    location->crc = entry->crc32;
    if (!_media)
        _media = std::make_shared<MediaSource>(_zipArchive, location->path);
    const std::shared_ptr<MediaSource> media = std::static_pointer_cast<MediaSource>(_media);
    location->load = [media, name](const fla::ByteLocation& at, std::vector<uint8_t>& out) {
        return media->read(name, at.crc, at.size, out);
    };
    return fla::LazyBytes(location);
}

std::string ZipReader::errorString() const
{
    return _errorString;
}
