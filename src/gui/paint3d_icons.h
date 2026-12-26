#pragma once

#include <QIcon>

/// The icons of the 3D Paint window, drawn in the theme's icon color like
/// those of the toolbox.
namespace paint3dicons {

enum class Icon
{
    None,
    Paint,
    Erase,
    Strokes,
    Place,
    Stamp,
    Undo,
    Redo,
    Add,
    Duplicate,
    Delete,
    Arrange,
    Drawing,
    Show,
    FromCamera,
    SetCamera,
    KeyModel,
    Recolor,
    Fill,
    Options,
    Move,
    Turn,
    Resize,
    OwnAxes,
    Snap,
    OnSurfaces,
    ToEdges,
    SharePaint
};

QIcon icon(Icon which);

} // namespace paint3dicons
