#include "test_util.h"

#include "../src/data/document.h"
#include "../src/data/fla_document.h"
#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/data/symbol.h"
#include "../src/data/symbol_instance.h"
#include "../src/data/symbol_list.h"
#include "../src/data/timeline.h"
#include "../src/data/video_instance.h"
#include "../src/edit/command_stack.h"
#include "../src/edit/element_clone.h"
#include "../src/edit/html5_export.h"
#include "../src/edit/new_document.h"
#include "../src/edit/phoenix_features.h"
#include "../src/edit/swf_movie.h"
#include "../src/edit/video_item.h"
#include "../src/parser/document_parser.h"
#include "../src/phx/phx_document.h"
#include "../src/util/swf_writer.h"
#include "../src/writer/xfl_writer.h"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>

namespace {

const char* const kVideoDocument =
    "<DOMDocument xmlns='http://ns.adobe.com/xfl/2008/' width='550' height='400'>"
    "<media>"
    "<DOMVideoItem name='clip.mp4' itemID='1-1' fps='24' width='320' height='180' length='2' "
    "phoenixVideo='M 1 1.mp4' phoenixVideoFrames='48'/>"
    "<DOMVideoItem name='old.flv' itemID='1-2' videoDataHRef='M 2 1.dat' width='160' height='120'/>"
    "</media>"
    "<timelines><DOMTimeline name='Scene 1'><layers>"
    "<DOMLayer name='Layer 1'><frames>"
    "<DOMFrame index='0' duration='48'><elements>"
    "<DOMVideoInstance libraryItemName='clip.mp4' frameRight='6400' frameBottom='3600' name='screen'>"
    "<matrix><Matrix tx='5' ty='6'/></matrix></DOMVideoInstance>"
    "</elements></DOMFrame>"
    "</frames></DOMLayer>"
    "</layers></DOMTimeline></timelines></DOMDocument>";

std::unique_ptr<fla::Document> parsed(const std::string& xml)
{
    DocumentParser parser(nullptr);
    return std::unique_ptr<fla::Document>(parser.parse(xml, nullptr));
}

fla::VideoInstance* firstVideo(fla::Document& document)
{
    if (document.timelines.empty() || document.timelines[0]->layers.empty() ||
        document.timelines[0]->layers[0]->frames.empty())
        return nullptr;
    return fla::video::instanceOn(*document.timelines[0]->layers[0]->frames[0]);
}

/// A keyframe from \a index for \a duration frames, holding \a video when
/// it is named.
fla::Frame* addKey(fla::Layer& layer, int index, int duration, const char* video)
{
    fla::Frame* frame = new fla::Frame(&layer);
    frame->index = index;
    frame->duration = duration;
    if (video)
    {
        fla::VideoInstance* instance = new fla::VideoInstance(frame);
        instance->libraryItemName = video;
        frame->elements.push_back(instance);
    }
    layer.frames.push_back(frame);
    return frame;
}

/// A new document with a library video of \a frames frames, placed on its
/// first layer for as many frames.
std::unique_ptr<fla::FLADocument> documentWithVideo(int frames)
{
    std::unique_ptr<fla::FLADocument> document(fla::createEmptyDocument(640, 360, 24.0));
    if (!document || !document->document || document->document->timelines.empty() ||
        document->document->timelines[0]->layers.empty() || document->document->timelines[0]->layers[0]->frames.empty())
        return nullptr;
    fla::Document& data = *document->document;
    fla::video::Item item;
    item.name = "clip.mp4";
    item.width = 320;
    item.height = 180;
    item.fps = 24.0;
    item.frames = frames;
    item.data = {1, 2, 3, 4, 5};
    fla::AddVideoCommand command(&data, item, "Import Video");
    command.redo();
    fla::Frame* frame = data.timelines[0]->layers[0]->frames[0];
    frame->duration = frames;
    fla::VideoInstance* instance = fla::video::newInstance(command.video(), frame);
    instance->transform.tx = 12.0;
    frame->elements.push_back(instance);
    return document;
}

/// An FLV tag of \a kind holding \a data.
void flvTag(std::vector<uint8_t>& flv, int kind, const std::vector<uint8_t>& data)
{
    const size_t start = flv.size();
    flv.push_back(static_cast<uint8_t>(kind));
    flv.push_back(static_cast<uint8_t>(data.size() >> 16));
    flv.push_back(static_cast<uint8_t>(data.size() >> 8));
    flv.push_back(static_cast<uint8_t>(data.size()));
    flv.insert(flv.end(), 7, 0);
    flv.insert(flv.end(), data.begin(), data.end());
    const size_t size = flv.size() - start;
    for (int shift = 24; shift >= 0; shift -= 8)
        flv.push_back(static_cast<uint8_t>(size >> shift));
}

/// The tags of an SWF that was not compressed, in order: code and body.
std::vector<std::pair<int, std::vector<uint8_t>>> swfTags(const std::vector<uint8_t>& file)
{
    std::vector<std::pair<int, std::vector<uint8_t>>> tags;
    size_t at = 8 + (5 + (file[8] >> 3) * 4 + 7) / 8 + 4;
    while (at + 2 <= file.size())
    {
        const int header = file[at] | (file[at + 1] << 8);
        at += 2;
        size_t length = header & 0x3F;
        if (length == 0x3F)
        {
            length = file[at] | (file[at + 1] << 8) | (file[at + 2] << 16) | (static_cast<size_t>(file[at + 3]) << 24);
            at += 4;
        }
        if (at + length > file.size())
            break;
        tags.emplace_back(header >> 6, std::vector<uint8_t>(file.begin() + static_cast<std::ptrdiff_t>(at),
                                           file.begin() + static_cast<std::ptrdiff_t>(at + length)));
        at += length;
    }
    return tags;
}

/// Gives a layer's video as a piece, the frame of it the timeline's.
class VideoDrawer : public fla::swfmovie::Drawer
{
public:
    std::vector<fla::swfmovie::Piece> layerFrame(const fla::Layer& layer, int frame, swf::Writer&) override
    {
        std::vector<fla::swfmovie::Piece> pieces;
        const fla::VideoInstance* video = layer.frames.empty() ? nullptr : fla::video::instanceOn(*layer.frames[0]);
        if (video)
        {
            fla::swfmovie::Piece piece;
            piece.element = 0;
            piece.video = video->libraryItemName;
            piece.ratio = fla::video::frameOf(*video, frame);
            piece.matrix.tx = video->transform.tx;
            pieces.push_back(piece);
        }
        return pieces;
    }
};

/// The same, and a button on a layer as a piece for the movie to place.
class ButtonDrawer : public VideoDrawer
{
public:
    std::vector<fla::swfmovie::Piece> layerFrame(const fla::Layer& layer, int frame, swf::Writer& writer) override
    {
        std::vector<fla::swfmovie::Piece> pieces = VideoDrawer::layerFrame(layer, frame, writer);
        for (const fla::Element* element : layer.frames.empty() ? std::vector<fla::Element*>() : layer.frames[0]->elements)
            if (element->elementType() == fla::Element::Type::SymbolInstance)
            {
                fla::swfmovie::Piece piece;
                piece.element = 0;
                piece.instance = static_cast<const fla::SymbolInstance*>(element);
                pieces.push_back(piece);
            }
        return pieces;
    }
};

/// Hands out the videos asked for.
class VideoArt : public fla::html5::ArtSource
{
public:
    std::vector<std::string> names;

    std::string art(const fla::Element&) override { return std::string(); }
    int bitmap(const fla::Bitmap&) override { return -1; }
    int sound(const std::string&) override { return -1; }
    int video(const std::string& name) override
    {
        const auto found = std::find(names.begin(), names.end(), name);
        if (found != names.end())
            return static_cast<int>(found - names.begin());
        names.push_back(name);
        return static_cast<int>(names.size()) - 1;
    }
    std::string images() override { return "[]"; }
    std::string sounds() override { return "[]"; }
    std::string videos() override { return names.empty() ? "[]" : "[{\"src\":\"video0.mp4\"}]"; }
};

} // namespace

TEST(video_instances_and_items_are_read_and_written_back)
{
    std::unique_ptr<fla::Document> document = parsed(kVideoDocument);
    CHECK(document != nullptr);
    if (!document)
        return;
    // The item Phoenix plays, and the one it only keeps.
    CHECK(document->videos.size() == 2);
    const fla::Document::VideoInfo* clip = fla::video::find(*document, "clip.mp4");
    const fla::Document::VideoInfo* old = fla::video::find(*document, "old.flv");
    CHECK(clip && clip->dataPath == "bin/M 1 1.mp4" && clip->frames == 48 && clip->width == 320 && clip->fps == 24.0);
    CHECK(old && old->dataPath.empty() && old->frames == 0 && old->embedded);

    fla::VideoInstance* video = firstVideo(*document);
    CHECK(video != nullptr);
    if (!video)
        return;
    CHECK(video->libraryItemName == "clip.mp4" && video->width() == 320.0 && video->height() == 180.0);
    CHECK(video->transform.tx == 5.0 && video->transform.ty == 6.0);

    // Moved, it is written where it now is, with what it had.
    video->transform.tx = 40.0;
    fla::XFLWriter writer;
    const std::string written = writer.writeDocument(*document);
    CHECK(written.find("<DOMVideoInstance libraryItemName=\"clip.mp4\" frameRight=\"6400\" frameBottom=\"3600\"") !=
          std::string::npos);
    CHECK(written.find("name=\"screen\"") != std::string::npos);
    CHECK(written.find("phoenixVideoFrames=\"48\"") != std::string::npos);
    std::unique_ptr<fla::Document> again = parsed(written);
    fla::VideoInstance* back = again ? firstVideo(*again) : nullptr;
    CHECK(back && back->transform.tx == 40.0 && back->transform.ty == 6.0 && back->frameRight == 6400);

    // A copy is a video too.
    std::unique_ptr<fla::Element> copy(fla::cloneElement(*video, nullptr));
    const auto* copied = dynamic_cast<const fla::VideoInstance*>(copy.get());
    CHECK(copied && copied->libraryItemName == "clip.mp4" && copied->frameBottom == 3600);

    CHECK(videoInstanceFromXml("<DOMSymbolInstance libraryItemName='a'/>", nullptr) == nullptr);
    std::unique_ptr<fla::VideoInstance> alone(
        videoInstanceFromXml("<DOMVideoInstance libraryItemName='b.mp4' frameRight='200' frameBottom='100'/>", nullptr));
    CHECK(alone && alone->libraryItemName == "b.mp4" && alone->width() == 10.0);
}

TEST(a_video_plays_on_through_keyframes_that_follow_one_another)
{
    fla::Layer layer(nullptr);
    fla::Frame* first = addKey(layer, 0, 10, "clip.mp4");
    fla::Frame* second = addKey(layer, 10, 10, "clip.mp4");
    addKey(layer, 20, 5, nullptr);
    fla::Frame* later = addKey(layer, 25, 10, "clip.mp4");
    fla::Frame* other = addKey(layer, 35, 10, "other.mp4");

    CHECK(fla::video::frameOf(*fla::video::instanceOn(*first), 7) == 7);
    // A keyframe part way does not start it again.
    CHECK(fla::video::frameOf(*fla::video::instanceOn(*second), 15) == 15);
    // After a gap, or another video, it starts from its first frame.
    CHECK(fla::video::frameOf(*fla::video::instanceOn(*later), 27) == 2);
    CHECK(fla::video::frameOf(*fla::video::instanceOn(*other), 36) == 1);

    // Past its end it holds its last frame; with no frames it shows none.
    fla::Document::VideoInfo info;
    info.frames = 12;
    CHECK(fla::video::shownFrame(info, *fla::video::instanceOn(*second), 11) == 11);
    CHECK(fla::video::shownFrame(info, *fla::video::instanceOn(*second), 15) == 11);
    info.frames = 0;
    CHECK(fla::video::shownFrame(info, *fla::video::instanceOn(*second), 15) == -1);
}

TEST(adding_a_video_to_the_library_can_be_undone_and_is_saved)
{
    std::unique_ptr<fla::FLADocument> document(fla::createEmptyDocument(640, 360, 24.0));
    CHECK(document && document->document);
    if (!document || !document->document || document->document->timelines.empty())
        return;
    fla::Document& data = *document->document;
    fla::video::Item item;
    item.name = "clip.mp4";
    item.sourcePath = "C:/footage/clip & more.mp4";
    item.width = 320;
    item.height = 180;
    item.fps = 24.0;
    item.frames = 48;
    item.data = {1, 2, 3, 4, 5};

    fla::CommandStack stack;
    auto* command = new fla::AddVideoCommand(&data, item, "Import Video");
    const fla::Document::VideoInfo info = command->video();
    stack.push(fla::CommandPtr(command));
    CHECK(data.videos.size() == 1 && data.extraMedia.size() == 1 && data.extraFiles.size() == 1);
    CHECK(info.name == "clip.mp4" && info.frames == 48 && info.dataPath.rfind("bin/", 0) == 0);
    const fla::LazyBytes* bytes = fla::video::dataOf(data, info);
    CHECK(bytes && bytes->size() == 5);
    stack.undo();
    CHECK(data.videos.empty() && data.extraMedia.empty() && data.extraFiles.empty());
    stack.redo();
    CHECK(data.videos.size() == 1 && data.extraFiles.size() == 1);

    // A document with a video uses a Phoenix feature other apps lack.
    const std::vector<std::string> features = fla::features::ids(fla::features::used(data));
    CHECK(std::find(features.begin(), features.end(), "video") != features.end());

    // Placed, saved as a Phoenix document and read back.
    fla::Layer* layer = data.timelines[0]->layers.empty() ? nullptr : data.timelines[0]->layers[0];
    CHECK(layer && !layer->frames.empty());
    if (!layer || layer->frames.empty())
        return;
    fla::Frame* frame = layer->frames[0];
    fla::VideoInstance* instance = fla::video::newInstance(info, frame);
    instance->transform.tx = 12.0;
    frame->elements.push_back(instance);

    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "phoenix_video_tests";
    std::filesystem::create_directories(folder);
    const std::string path = (folder / "video.phx").string();
    std::string error;
    const std::shared_ptr<phx::SaveSnapshot> snapshot = phx::snapshot(data, phx::SaveOptions(), error);
    CHECK(snapshot != nullptr);
    if (!snapshot)
        return;
    CHECK(phx::write(*snapshot, path, error));
    std::string warning;
    bool readOnly = false;
    std::unique_ptr<fla::FLADocument> back(phx::load(path, error, warning, readOnly));
    CHECK(back && back->document);
    if (!back || !back->document)
        return;
    const fla::Document::VideoInfo* read = fla::video::find(*back->document, "clip.mp4");
    CHECK(read && read->frames == 48 && read->width == 320 && read->dataPath == info.dataPath);
    const fla::LazyBytes* readBytes = read ? fla::video::dataOf(*back->document, *read) : nullptr;
    CHECK(readBytes && readBytes->get() == std::vector<uint8_t>({1, 2, 3, 4, 5}));
    fla::VideoInstance* placed = firstVideo(*back->document);
    CHECK(placed && placed->libraryItemName == "clip.mp4" && placed->transform.tx == 12.0 && placed->width() == 320.0);
}

TEST(an_flv_gives_an_swf_its_video_pictures)
{
    // A file's header, then a script tag, a key picture, a sound tag and a
    // picture that follows: Sorenson H.263, codec 2.
    std::vector<uint8_t> flv = {'F', 'L', 'V', 1, 5, 0, 0, 0, 9, 0, 0, 0, 0};
    flvTag(flv, 18, {2, 0, 0});
    flvTag(flv, 9, {0x12, 10, 11, 12});
    flvTag(flv, 8, {0x2F, 1, 2});
    flvTag(flv, 9, {0x22, 20, 21});
    const swf::VideoStream video = swf::videoFromFlv(flv, 320, 180);
    CHECK(video.codec == 2 && video.width == 320 && video.height == 180);
    CHECK(video.frames.size() == 2);
    if (video.frames.size() == 2)
    {
        CHECK(video.frames[0] == std::vector<uint8_t>({10, 11, 12}));
        CHECK(video.frames[1] == std::vector<uint8_t>({20, 21}));
    }
    // Another codec's pictures are not an SWF's to hold this way, and
    // what is not an FLV has none.
    std::vector<uint8_t> other = {'F', 'L', 'V', 1, 5, 0, 0, 0, 9, 0, 0, 0, 0};
    flvTag(other, 9, {0x17, 1, 2, 3});
    CHECK(swf::videoFromFlv(other, 320, 180).frames.empty());
    CHECK(swf::videoFromFlv({1, 2, 3}, 320, 180).frames.empty());

    swf::Writer writer(100, 100, 24.0, swf::Color{255, 255, 255, 255});
    const int id = writer.defineVideoStream(video);
    CHECK(id > 0);
    CHECK(writer.defineVideoStream(swf::VideoStream()) == 0);
    writer.videoFrame(id, 1, video.frames[1]);
    bool defined = false, pictured = false;
    for (const auto& [code, body] : swfTags(writer.finish(false)))
    {
        if (code == 60)
            defined = body == std::vector<uint8_t>({static_cast<uint8_t>(id), 0, 2, 0, 0x40, 0x01, 180, 0, 1, 2});
        if (code == 61)
            pictured = body == std::vector<uint8_t>({static_cast<uint8_t>(id), 0, 1, 0, 20, 21});
    }
    CHECK(defined);
    CHECK(pictured);
}

TEST(an_swf_movie_plays_a_video_a_picture_a_frame)
{
    std::unique_ptr<fla::FLADocument> document = documentWithVideo(4);
    CHECK(document != nullptr);
    if (!document)
        return;
    swf::VideoStream stream;
    stream.width = 320;
    stream.height = 180;
    stream.frames = {{1}, {2}, {3}, {4}};
    int asked = 0;
    fla::swfmovie::Options options;
    options.video = [&](const std::string& name) -> const swf::VideoStream* {
        ++asked;
        return name == "clip.mp4" ? &stream : nullptr;
    };
    swf::Writer writer(640, 360, 24.0, swf::Color{255, 255, 255, 255});
    VideoDrawer drawer;
    fla::swfmovie::Movie movie(*document->document, writer, drawer, options);
    CHECK(movie.write() == 4);
    CHECK(movie.problems().empty());
    CHECK(asked == 1);
    // The stream once, then on each frame its picture and the stream
    // placed (or moved on) with that frame as its ratio.
    int streams = 0, stream_id = 0, shown = 0;
    std::vector<int> pictures, ratios;
    for (const auto& [code, body] : swfTags(writer.finish(false)))
    {
        if (code == 60)
        {
            ++streams;
            stream_id = body[0] | (body[1] << 8);
            CHECK(body[2] == 4 && body[4] == 0x40 && body[5] == 0x01 && body[6] == 180);
        }
        else if (code == 61)
        {
            CHECK((body[0] | (body[1] << 8)) == stream_id && body.size() == 5 && body[4] == body[2] + 1);
            CHECK(static_cast<int>(pictures.size()) == shown);
            pictures.push_back(body[2] | (body[3] << 8));
        }
        else if (code == 26 && (body[0] & 0x10))
        {
            // Flags, depth, then the character when it is placed anew, a
            // matrix when it has one, and the ratio.
            CHECK(static_cast<int>(pictures.size()) == shown + 1);
            ratios.push_back(body[body.size() - 2] | (body[body.size() - 1] << 8));
        }
        else if (code == 1)
            ++shown;
    }
    CHECK(streams == 1);
    CHECK(pictures == std::vector<int>({0, 1, 2, 3}));
    CHECK(ratios == std::vector<int>({0, 1, 2, 3}));

    // With no one to give the video, the movie goes without it and says so.
    swf::Writer bare(640, 360, 24.0, swf::Color{255, 255, 255, 255});
    fla::swfmovie::Movie without(*document->document, bare, drawer);
    without.write();
    CHECK(without.problems().size() == 1);
    for (const auto& [code, body] : swfTags(bare.finish(false)))
        CHECK(code != 60 && code != 61);
}

TEST(an_html5_page_plays_a_video_in_step_with_its_timeline)
{
    std::unique_ptr<fla::FLADocument> document = documentWithVideo(4);
    CHECK(document != nullptr);
    if (!document)
        return;
    // Held on after the video's end, and a second keyframe that carries on.
    fla::Layer* layer = document->document->timelines[0]->layers[0];
    layer->frames[0]->duration = 3;
    addKey(*layer, 3, 3, "clip.mp4");
    VideoArt art;
    std::vector<std::string> notes;
    const std::string content = fla::html5::content(*document->document, art, fla::html5::Options(), &notes);
    CHECK(notes.empty());
    CHECK(art.names == std::vector<std::string>({"clip.mp4"}));
    CHECK(content.find("\"videos\":[{\"src\":\"video0.mp4\"}]") != std::string::npos);
    CHECK(content.find("\"t\":\"v\",\"id\":0,\"m\":[1,0,0,1,12,0]}") != std::string::npos);
    CHECK(content.find("\"t\":\"v\",\"id\":0,\"vf\":2,\"m\":") != std::string::npos);
    CHECK(content.find("\"t\":\"v\",\"id\":0,\"vf\":3") != std::string::npos);
    CHECK(content.find("\"vf\":4") == std::string::npos);

    // A video Phoenix has no pictures for is left out, with a note.
    document->document->extraFiles.clear();
    VideoArt none;
    const std::string bare = fla::html5::content(*document->document, none, fla::html5::Options(), &notes);
    CHECK(bare.find("\"t\":\"v\"") == std::string::npos && bare.find("\"videos\"") == std::string::npos);
    CHECK(notes.size() == 1);
}

TEST(an_swf_button_plays_its_video_while_the_pointer_is_over_it)
{
    // A button whose four states are one span holding a video: each state
    // shows the frame of the video it is on, and the over state plays on.
    std::unique_ptr<fla::FLADocument> document = documentWithVideo(4);
    CHECK(document != nullptr);
    if (!document)
        return;
    fla::Document& data = *document->document;
    fla::Layer* stage = data.timelines[0]->layers[0];
    fla::Frame* frame = stage->frames[0];
    fla::Element* video = frame->elements[0];
    frame->elements.clear();
    frame->duration = 1;

    std::unique_ptr<fla::Symbol> owned(new fla::Symbol(nullptr));
    fla::Symbol* symbol = owned.get();
    symbol->name = "Play";
    symbol->symbolType = fla::SymbolType::Button;
    auto* timeline = new fla::Timeline(symbol);
    auto* layer = new fla::Layer(timeline);
    auto* states = new fla::Frame(layer);
    states->index = 0;
    states->duration = 4;
    video->parent = states;
    states->elements.push_back(video);
    layer->frames.push_back(states);
    timeline->layers.push_back(layer);
    symbol->timelines.push_back(timeline);
    auto* instance = new fla::SymbolInstance(frame);
    instance->libraryItemName = symbol->name;
    instance->symbol = symbol;
    instance->symbolType = fla::SymbolType::Button;
    frame->elements.push_back(instance);

    swf::VideoStream stream;
    stream.width = 320;
    stream.height = 180;
    stream.frames = {{1}, {2}, {3}, {4}};
    fla::swfmovie::Options options;
    options.video = [&](const std::string&) { return &stream; };
    swf::Writer writer(640, 360, 24.0, swf::Color{255, 255, 255, 255});
    ButtonDrawer drawer;
    fla::swfmovie::Movie movie(data, writer, drawer, options);
    movie.write();
    CHECK(movie.problems().empty());
    // A clip for each state: the pictures up to its frame, then the stream
    // placed at that frame.
    std::vector<std::vector<int>> clips;
    int streams = 0, buttons = 0, playing = 0;
    for (const auto& [code, body] : swfTags(writer.finish(false)))
    {
        streams += code == 60;
        buttons += code == 34;
        CHECK(code != 61);
        if (code != 39)
            continue;
        std::vector<int> pictures;
        int ratio = -1, shows = 0;
        std::vector<uint8_t> inner(8, 0);
        inner.push_back(0);
        inner.insert(inner.end(), 4, 0);
        inner.insert(inner.end(), body.begin() + 4, body.end());
        for (const auto& [innerCode, innerBody] : swfTags(inner))
        {
            if (innerCode == 61)
                pictures.push_back(innerBody[2]);
            if (innerCode == 26 && (innerBody[0] & 0x10))
                ratio = innerBody[innerBody.size() - 2];
            shows += innerCode == 1;
        }
        // The over state (on the video's frame 1) plays on to its end, a
        // frame of the video a frame; the others hold theirs.
        playing += shows == 3 && pictures.size() == 4;
        CHECK(shows == 1 || (shows == 3 && pictures.size() == 4));
        CHECK(!pictures.empty() && ratio == pictures.back() && static_cast<int>(pictures.size()) == ratio + 1);
        clips.push_back(pictures);
    }
    CHECK(streams == 1);
    CHECK(buttons == 1);
    CHECK(clips.size() == 4);
    CHECK(playing == 1);
}
