#include "test_util.h"

#include "../src/data/document.h"
#include "../src/data/fla_document.h"
#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/data/timeline.h"
#include "../src/data/video_instance.h"
#include "../src/edit/command_stack.h"
#include "../src/edit/element_clone.h"
#include "../src/edit/new_document.h"
#include "../src/edit/phoenix_features.h"
#include "../src/edit/video_item.h"
#include "../src/parser/document_parser.h"
#include "../src/phx/phx_document.h"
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
