#pragma once

#include "../native_map_view.hpp"

class SessionMap : public dillen::apps::NativeMapView
{
public:
    SessionMap() { SetInputExtent(1600, 900); }
};
