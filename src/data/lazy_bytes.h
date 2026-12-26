#pragma once

#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

namespace fla {

/// Where bytes lie in a file, for loading them only when they are first
/// needed: a Phoenix document's media stay on disk until something shows
/// them. One location is shared by every holder of the same bytes, so a save
/// that moves them to a new file points them all there at once.
struct ByteLocation
{
    /// Reads the bytes; false when the file is gone or damaged.
    std::function<bool(const ByteLocation&, std::vector<uint8_t>&)> load;
    /// The file and the part of it, for the loader and for copying the
    /// stored bytes into a new file unchanged.
    std::string path;
    uint64_t offset = 0;
    uint64_t storedLength = 0;
    uint64_t length = 0;
    uint32_t flags = 0;
    uint32_t crc = 0;
    uint32_t type = 0;
    uint32_t mediaId = 0;
    /// The bytes' own length and hash, known without reading them.
    uint64_t size = 0;
    uint64_t hash = 0;
};

/// Bytes held in memory, or read from where they lie when first asked for
/// and kept from then on. Reads like a const std::vector<uint8_t>.
class LazyBytes
{
public:
    LazyBytes() = default;
    LazyBytes(std::vector<uint8_t> bytes)
        : _state(std::make_shared<State>())
    {
        _state->bytes = std::move(bytes);
        _state->loaded = true;
    }
    explicit LazyBytes(std::shared_ptr<ByteLocation> location)
        : _state(std::make_shared<State>())
    {
        _state->location = std::move(location);
        // Remembered while it lives, so a save about to replace the file
        // it lies in can hold on to it (keepFrom).
        std::lock_guard<std::mutex> lock(watchedMutex());
        std::vector<std::weak_ptr<State>>& all = watched();
        if (all.size() == all.capacity())
        {
            std::vector<std::weak_ptr<State>> live;
            for (const std::weak_ptr<State>& state : all)
                if (!state.expired())
                    live.push_back(state);
            live.reserve(live.size() * 2 + 64);
            all.swap(live);
        }
        all.push_back(_state);
    }

    /// An immutable snapshot that can produce its encoding on demand. Copies
    /// (including undo and background saves) share the same one-time conversion.
    static LazyBytes generated(std::function<std::vector<uint8_t>()> encode)
    {
        LazyBytes result;
        result._state = std::make_shared<State>();
        result._state->encode = std::move(encode);
        return result;
    }

    LazyBytes& operator=(std::vector<uint8_t> bytes)
    {
        *this = LazyBytes(std::move(bytes));
        return *this;
    }

    /// The bytes, read now if they have not been.
    const std::vector<uint8_t>& get() const
    {
        static const std::vector<uint8_t> none;
        if (!_state)
            return none;
        std::lock_guard<std::mutex> lock(_state->mutex);
        if (!_state->loaded)
        {
            const ByteLocation* location = _state->location.get();
            if (_state->encode)
            {
                _state->bytes = _state->encode();
                _state->encode = {};
            }
            else if (location)
                _state->failed = !read(*location, _state->bytes);
            _state->loaded = true;
        }
        return _state->bytes;
    }

    /// Whether the bytes are in memory or can be read. False when they lie in
    /// a file that is gone or changed: get() then gives none, and a save must
    /// stop rather than write them as empty. Asked again, it tries again.
    bool readable() const
    {
        get();
        if (!_state)
            return true;
        std::lock_guard<std::mutex> lock(_state->mutex);
        if (_state->failed && _state->location)
            _state->failed = !read(*_state->location, _state->bytes);
        return !_state->failed;
    }

    /// Whether the last read of the bytes failed.
    bool failed() const
    {
        if (!_state)
            return false;
        std::lock_guard<std::mutex> lock(_state->mutex);
        return _state->failed;
    }

    /// Called before the file at \a path (as samePath writes it) is replaced. Bytes lying in it that
    /// \a stays does not vouch for are read and held in memory from then on:
    /// a deleted bitmap's, say, which undo may still bring back.
    static void keepFrom(const std::string& path, const std::function<bool(const ByteLocation&)>& stays)
    {
        std::vector<std::shared_ptr<State>> states;
        {
            std::lock_guard<std::mutex> lock(watchedMutex());
            for (const std::weak_ptr<State>& state : watched())
                if (std::shared_ptr<State> live = state.lock())
                    states.push_back(std::move(live));
        }
        for (const std::shared_ptr<State>& state : states)
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->location || state->location->path != path || stays(*state->location))
                continue;
            if (!state->loaded)
            {
                state->failed = !read(*state->location, state->bytes);
                state->loaded = true;
            }
            if (!state->failed)
                state->location.reset();
        }
    }
    operator const std::vector<uint8_t>&() const { return get(); }

    /// Answered from the location without reading, when not read yet.
    bool empty() const { return size() == 0; }
    size_t size() const
    {
        if (!_state)
            return 0;
        {
            std::lock_guard<std::mutex> lock(_state->mutex);
            if (!_state->loaded && _state->location)
                return static_cast<size_t>(_state->location->size);
        }
        return get().size();
    }
    const uint8_t* data() const { return get().data(); }
    std::vector<uint8_t>::const_iterator begin() const { return get().begin(); }
    std::vector<uint8_t>::const_iterator end() const { return get().end(); }
    bool operator==(const LazyBytes& other) const { return get() == other.get(); }

    /// Where the bytes lie on disk, if they came from there unchanged;
    /// null for bytes made in memory.
    const std::shared_ptr<ByteLocation>& location() const
    {
        static const std::shared_ptr<ByteLocation> none;
        return _state ? _state->location : none;
    }
    /// Points the bytes at where a save has just put them, so later reads
    /// and saves find them there. The bytes themselves do not change.
    void relocate(std::shared_ptr<ByteLocation> location) const
    {
        if (!_state)
            return;
        std::lock_guard<std::mutex> lock(_state->mutex);
        _state->location = std::move(location);
        // Read again from there if it could not be from where it was.
        if (_state->failed)
        {
            _state->failed = false;
            _state->loaded = false;
        }
    }

    /// Stands for these very bytes: a holder of the token can tell whether
    /// they are still the ones it saw (it is not expired and locks to the
    /// same object) without reading them, and without being fooled by
    /// another set of bytes taking their address after they are freed.
    std::weak_ptr<const void> token() const { return std::shared_ptr<const void>(_state); }

    /// Lets go of bytes read from where they lie, to be read again when next
    /// asked for, so a document put aside keeps little in memory. Bytes made
    /// in memory stay, and so do bytes another holder shares (a copy in
    /// another document, a save under way), which may be reading them. True
    /// when they were let go.
    bool unload() const
    {
        if (!_state || _state.use_count() != 1)
            return false;
        std::lock_guard<std::mutex> lock(_state->mutex);
        if (!_state->loaded || !_state->location || !_state->location->load)
            return false;
        std::vector<uint8_t>().swap(_state->bytes);
        _state->loaded = false;
        return true;
    }

    /// Whether the bytes have been read into memory.
    bool loaded() const
    {
        if (!_state)
            return true;
        std::lock_guard<std::mutex> lock(_state->mutex);
        return _state->loaded;
    }

private:
    struct State
    {
        std::mutex mutex;
        std::vector<uint8_t> bytes;
        std::shared_ptr<ByteLocation> location;
        std::function<std::vector<uint8_t>()> encode;
        bool loaded = false;
        bool failed = false;
    };

    static bool read(const ByteLocation& location, std::vector<uint8_t>& bytes)
    {
        // Read while painting or playing, where nothing catches: bytes too
        // big for memory are bytes that cannot be read.
        try
        {
            if (location.load && location.load(location, bytes))
                return true;
        }
        catch (const std::bad_alloc&)
        {
        }
        catch (const std::exception&)
        {
        }
        std::vector<uint8_t>().swap(bytes);
        return false;
    }

    static std::mutex& watchedMutex()
    {
        static std::mutex mutex;
        return mutex;
    }
    static std::vector<std::weak_ptr<State>>& watched()
    {
        static std::vector<std::weak_ptr<State>> states;
        return states;
    }

    // Copies share the bytes, as the value they hold never changes; a new
    // value is a new state.
    std::shared_ptr<State> _state;
};

} // namespace fla
