#pragma once

#include <functional>
#include <string>

class QWidget;
namespace fla { class Timeline; }

void editPropertyLink(QWidget* parent, const fla::Timeline* timeline, int now, const std::string& previous,
    std::function<void(const std::string&)> apply);
