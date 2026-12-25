#pragma once

#include "../../src/paint3d/painted3d.h"

/// The test scene of the painted 3D prototype: a village painted by a stand-in
/// for an artist. It turns the view square to each surface of the guide and
/// draws pen gestures over it, picking the brush and the color by what the
/// surface is made of and how the sun falls on it.
namespace painted3d {

struct VillagePaint
{
    /// More or fewer strokes than usual: 1 is the full painting.
    double density = 1.0;
};

/// Every stroke of the painting, the same ones each time.
std::vector<SurfaceStroke> paintVillage(const Model& model, const VillagePaint& settings = {});

/// The fly-through: in over the fjord, past the ship and the dock, up the
/// street to the great hall, and up over the roofs. And its length, in seconds.
std::vector<CameraKey> villageFlight();
double villageFlightLength();

/// The air in the scene.
RenderSettings villageAir();

} // namespace painted3d
