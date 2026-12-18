#pragma once
#include <stdbool.h>
#include "car_history.h"

// Active location is independent of SD history; legacy /car.txt is migrated
// on first access. A history write is best-effort and reports its own status.
bool car_finder_save(double lat,double lon,car_history::Source source=car_history::Source::Gps,float accuracy=-1);
bool car_finder_restore(double lat,double lon); // no new history record
bool car_finder_clear();
bool car_finder_has();
bool car_finder_get(double* lat,double* lon);
bool car_finder_history_queued(); // result of latest save request

// Great-circle helpers, WGS84 sphere approximation.
double geo_distance_m(double lat1, double lon1, double lat2, double lon2);
double geo_bearing_deg(double lat1, double lon1, double lat2, double lon2); // 0=N, CW
