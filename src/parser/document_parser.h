#pragma once

#include "../data/document.h"
#include "zip_reader.h"
#include <cstdint>
#include <string>

namespace fla {
class DOMElement;
class VideoInstance;
}

/// The placed video (DOMVideoInstance) that \a xml is, for \a parent, which
/// the caller owns; null when it is anything else.
fla::VideoInstance* videoInstanceFromXml(const std::string& xml, fla::DOMElement* parent);

/// The document's library videos, read from the media items it keeps as
/// read (extraMedia).
void collectVideos(fla::Document& document);

class DocumentParser
{
public:
    DocumentParser(ZipReader* zipReader);

    fla::Document* parse(const std::string& xmlContent, fla::DOMElement* parent);

    std::string errorString() const
    {
        return _errorString;
    }

private:
    ZipReader* _zipReader;
    std::string _errorString;
};
