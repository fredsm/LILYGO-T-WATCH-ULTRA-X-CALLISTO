#pragma once
#include <stdint.h>
#include "gps_nmea_diagnostics.h"
#include "gps_orbit.h"
#include "gps_orbit_monitor.h"
#include "gps_aiding.h"
#include "gps_dbd_protocol.h"
gps_orbit::Observation gps_service_observation();
// Explicit registration export only; no serial logging or network transfer.
bool gps_service_registration_json(char* output,unsigned capacity,unsigned& size);
bool gps_service_poll_orbits(bool database);
bool gps_service_poll_identity(bool unique);
// UI only, never starts the receiver. Readback is scoped to this request.
gps_orbit::Send gps_service_set_orbit(bool on);
gps_orbit::Reply gps_service_orbit_reply();
void gps_service_cancel_orbit_query();
// Bounded UI-only MGA transport, one acknowledged frame in flight.
// The receiver session and UART guard are shared with the ordinary GPS parser.
gps_orbit::Send gps_service_enable_aid_ack();
gps_orbit::Send gps_service_send_aid(const uint8_t* frame,unsigned size);
gps_aiding::Ack gps_service_aid_reply();
void gps_service_cancel_aid();
// Separate receiver-private transport; never admitted through provider aid.
gps_orbit::Send gps_service_begin_dbd(uint8_t* data,unsigned capacity);
gps_dbd::CaptureProgress gps_service_dbd_progress();
void gps_service_end_dbd();
gps_orbit::Send gps_service_send_dbd(const uint8_t* data,unsigned size);
// UI owns power and UART begin/end; stop the session BEFORE driver teardown.
// Worker reads/parses the active UART and publishes immutable fixes.
void gps_service_init();
void gps_service_session(bool on);
void gps_service_tick();
uint32_t gps_service_backlog();

struct GpsServiceStats {uint32_t bytes=0, sentences=0, backlog_peak=0, saturated_reads=0;bool worker=false;};
GpsServiceStats gps_service_stats();

GpsDetails gps_service_details(); // immutable diagnostics, never powers receiver
