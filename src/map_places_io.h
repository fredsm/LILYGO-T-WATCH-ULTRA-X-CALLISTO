#pragma once
#include "map_saved_places.h"
namespace maps {
constexpr char places_import_root[]="/maps/savedplaces/import";
constexpr char places_export_root[]="/maps/savedplaces/export";
enum class PlacesFormat:uint8_t{CSV,JSON,GPX,GeoJSON,KML};
// Fixed import/export filenames, never overwrite an export.
// Worker only, caller holds StorageAccess. Import appends unique name/coordinate
// pairs transactionally; the on-disk database is untouched on any parse error.
PlacesStatus import_saved_places(SavedPlaces&,PlacesFormat,unsigned& added);
PlacesStatus export_saved_places(const SavedPlaces&,PlacesFormat);
const char* places_format_name(PlacesFormat);
}
