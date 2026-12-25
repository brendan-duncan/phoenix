#pragma once

#include "command.h"

#include <string>
#include <vector>

namespace fla {

class Layer;
class Timeline;

/// What names a layer rather than pointing at it: property links, live joint
/// patches, displacement maps, extra masks, shared 3D cameras, pins in 3D scenes and the node graph's Layer nodes.
namespace layers {

/// Commands that rename \a layer from \a from (its name until now) to \a to,
/// and have everything on \a timeline that names it follow. With another
/// layer also called \a from, links are left naming that one.
std::vector<CommandPtr> renameCommands(Timeline& timeline, Layer& layer, const std::string& to);

/// The same without the renaming itself, for a layer that already has, or
/// is about to be given, its new name.
std::vector<CommandPtr> followRename(Timeline& timeline, const Layer& layer, const std::string& from,
    const std::string& to);

/// Layers copied (\a copies, not yet on \a into) from ones named \a names:
/// what they say about each other names the copies. A copy that something
/// refers to by name gets a new one when \a into has a layer of that name,
/// as a link to one of two layers called the same has no source.
void untangleCopies(const std::vector<Layer*>& copies, const std::vector<std::string>& names, const Timeline& into);

} // namespace layers
} // namespace fla
