/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Bardia Moshiri <bardia@furilabs.com>
 */

#ifndef ORGANICMAPS_H
#define ORGANICMAPS_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OrganicMapsEngine OrganicMapsEngine;

typedef struct {
    double latitude;
    double longitude;
} OrganicMapsCoordinate;

typedef struct {
    double x;
    double y;
} OrganicMapsPoint;

typedef struct {
    OrganicMapsCoordinate position;
    double timestamp;
    double accuracy;
    double speed;
    double bearing;
} OrganicMapsFix;

typedef enum {
    OM_UNKNOWN,
    OM_DOWNLOADING,
    OM_APPLYING,
    OM_QUEUED,
    OM_FAILED,
    OM_OUTDATED,
    OM_INSTALLED,
    OM_ABSENT,
    OM_PARTIAL
} OrganicMapsMapStatus;

typedef enum {
    OM_DOWNLOAD,
    OM_UPDATE,
    OM_CANCEL,
    OM_RETRY,
    OM_DELETE
} OrganicMapsMapAction;

typedef struct {
    char id[256];
    char name[512];
    OrganicMapsMapStatus status;
    int error;
    int leaf;
    uint64_t size;
    uint64_t installed;
    uint64_t download;
    uint64_t received;
    uint64_t total;
} OrganicMapsRegion;

typedef struct {
    OrganicMapsCoordinate position;
    char name[512];
    char address[1024];
} OrganicMapsPlace;

typedef enum {
    OM_CAR,
    OM_BIKE,
    OM_WALK,
    OM_TRANSIT
} OrganicMapsProfile;

typedef enum {
    OM_AVOID_TOLL = 2,
    OM_AVOID_MOTORWAY = 4,
    OM_AVOID_FERRY = 8,
    OM_AVOID_UNPAVED = 16,
    OM_AVOID_STEPS = 32,
    OM_AVOID_TRAILS = 64
} OrganicMapsAvoid;

typedef enum {
    OM_ROUTE_PENDING = -1,
    OM_ROUTE_OK = 0,
    OM_ROUTE_CANCELLED = 1,
    OM_ROUTE_NO_POSITION = 2,
    OM_ROUTE_NO_START = 5,
    OM_ROUTE_NO_END = 6,
    OM_ROUTE_DIFFERENT_MAPS = 7,
    OM_ROUTE_NOT_FOUND = 8,
    OM_ROUTE_NEED_MAPS = 9,
    OM_ROUTE_INTERNAL_ERROR = 10,
    OM_ROUTE_OLD_MAP = 11,
    OM_ROUTE_NO_STOP = 12,
    OM_ROUTE_NO_TRANSIT = 13,
    OM_ROUTE_TOO_FAR_TO_WALK = 14,
    OM_ROUTE_RECONSTRUCTION_FAILED = 15,
    OM_ROUTE_WARNINGS = 16
} OrganicMapsRouteResult;

typedef struct {
    int building;
    int ready;
    int following;
    int rebuilding;
    int finished;
    OrganicMapsRouteResult result;
    float progress;
    size_t points;
    size_t missing;
} OrganicMapsRoute;

typedef struct {
    double remaining_m;
    double turn_m;
    double completion;
    double speed_limit_mps;
    int seconds;
    int exit_number;
    char turn[96];
    char next_turn[96];
    char pedestrian_turn[96];
    char street[512];
    char next_street[512];
    char following_street[512];
    size_t lanes;
} OrganicMapsGuidance;

typedef struct {
    char ways[256];
    char recommended[64];
} OrganicMapsLane;

typedef enum {
    OM_TOUCH_DOWN,
    OM_TOUCH_MOVE,
    OM_TOUCH_UP,
    OM_TOUCH_CANCEL
} OrganicMapsTouch;

typedef struct {
    char id[256];
    int64_t version;
    uint64_t bytes;
} OrganicMapsLocalMap;

typedef struct {
    OrganicMapsCoordinate center;
    int zoom;
    double degrees;
} OrganicMapsCamera;

typedef enum {
    OM_EVENT_SEARCH = 1u << 0,
    OM_EVENT_STORAGE = 1u << 1,
    OM_EVENT_ROUTE = 1u << 2,
    OM_EVENT_PROGRESS = 1u << 3,
    OM_EVENT_GUIDANCE = 1u << 4,
    OM_EVENT_SPEED_CAMERA = 1u << 5,
    OM_EVENT_VIEWPORT = 1u << 6,
    OM_EVENT_BOOKMARKS = 1u << 7,
    OM_EVENT_IMPORT = 1u << 8,
    OM_EVENT_HISTORY = 1u << 9,
    OM_EVENT_SETTINGS = 1u << 10,
    OM_EVENT_FRAME = 1u << 11
} OrganicMapsEvent;

/**
 * Receive changes on the thread’s GLib main context.
 *
 * @param engine Active engine, valid for queries during the callback
 * @param events Bitwise combination of OrganicMapsEvent values
 * @param data User context
 */
typedef void (*OrganicMapsCallback)(OrganicMapsEngine *engine, unsigned events, void *data);

typedef enum {
    OM_SPEED_AUTO,
    OM_SPEED_ALWAYS,
    OM_SPEED_NEVER
} OrganicMapsSpeedMode;

typedef enum {
    OM_METRIC,
    OM_IMPERIAL
} OrganicMapsUnits;

typedef struct {
    OrganicMapsSpeedMode speed_mode;
    OrganicMapsUnits units;
    int auto_zoom;
} OrganicMapsPreferences;

typedef struct {
    OrganicMapsCoordinate position;
    double limit_kmh;
    int visible;
    int exceeded;
} OrganicMapsSpeedCamera;

typedef struct {
    OrganicMapsCoordinate position;
    size_t vertex;
    unsigned exit_number;
    char turn[96];
    char pedestrian_turn[96];
} OrganicMapsManoeuvre;

typedef struct {
    size_t count;
    double ascent_m;
    double descent_m;
} OrganicMapsElevation;

typedef struct {
    double distance_m;
    double altitude_m;
} OrganicMapsSample;

typedef struct {
    uint64_t id;
    char name[512];
    size_t bookmarks;
    size_t tracks;
    size_t areas;
    int visible;
} OrganicMapsGroup;

typedef struct {
    uint64_t id;
    uint64_t group;
    OrganicMapsCoordinate position;
    char name[512];
} OrganicMapsBookmark;

typedef enum {
    OM_IMPORT_IDLE,
    OM_IMPORT_PENDING,
    OM_IMPORT_OK,
    OM_IMPORT_FAILED
} OrganicMapsImport;

/**
 * Read the saved car route exclusions.
 *
 * @param engine Active map engine
 * @param avoid Output mask of OrganicMapsAvoid flags
 * @return One on success, zero on failure
 */
int
organicmaps_car_avoidances(OrganicMapsEngine *engine, unsigned *avoid);

/**
 * Save car route exclusions for subsequent route calculations.
 *
 * @param engine Active map engine
 * @param avoid Mask of supported OrganicMapsAvoid flags
 * @return One on success, zero on failure
 */
int
organicmaps_set_car_avoidances(OrganicMapsEngine *engine, unsigned avoid);

/**
 * Read the most recent wrapper error.
 *
 * @return Borrowed string valid until the next operation
 */
const char *
organicmaps_error(void);

/**
 * Start the Organic Maps framework.
 *
 * @param resources data directory
 * @param writable Existing writable map directory
 * @return Owned engine or NULL
 */
OrganicMapsEngine *
organicmaps_create(const char *resources, const char *writable);

/**
 * Stop workers and release the framework.
 *
 * @param engine Engine on the main thread
 */
void
organicmaps_destroy(OrganicMapsEngine *engine);

/**
 * Look up the downloadable region containing a coordinate.
 *
 * @param engine Engine on the main thread
 * @param position WGS84 coordinates in degrees
 * @param region Destination for map metadata
 * @return One on success, zero on failure
 */
int
organicmaps_region_at(OrganicMapsEngine *engine, OrganicMapsCoordinate position,
                      OrganicMapsRegion *region);

/**
 * Read map state and download progress.
 *
 * @param engine Engine on the main thread
 * @param id Region ID or NULL for root
 * @param region Destination for map metadata
 * @return One on success, zero on failure
 */
int
organicmaps_region(OrganicMapsEngine *engine, const char *id, OrganicMapsRegion *region);

/**
 * List the children of a region.
 *
 * @param engine Engine on the main thread
 * @param id Region ID or NULL for root
 * @param count Number available through organicmaps_child
 * @return One on success, zero on failure
 */
int
organicmaps_children(OrganicMapsEngine *engine, const char *id, size_t *count);

/**
 * Read a child from the last listing.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param region Destination for map metadata
 * @return One on success, zero on failure
 */
int
organicmaps_child(OrganicMapsEngine *engine, size_t index, OrganicMapsRegion *region);

/**
 * Request a storage operation including all descendants.
 *
 * @param engine Engine on the main thread
 * @param id Explicit region ID
 * @param action Requested operation
 * @return One on success, zero on failure
 */
int
organicmaps_manage(OrganicMapsEngine *engine, const char *id, OrganicMapsMapAction action);

/**
 * Submit a GPS fix.
 *
 * @param engine Engine on the main thread
 * @param fix Unix seconds, accuracy in metres, speed in m/s and bearing in degrees, negative if unknown
 * @return One on success, zero on failure
 */
int
organicmaps_location(OrganicMapsEngine *engine, const OrganicMapsFix *fix);

/**
 * Update compass orientation.
 *
 * @param engine Engine on the main thread
 * @param degrees Clockwise degrees from north
 * @return One on success, zero on failure
 */
int
organicmaps_compass(OrganicMapsEngine *engine, double degrees);

/**
 * Start offline search around a point.
 *
 * @param engine Engine on the main thread
 * @param query Name, address or category
 * @param locale Language code
 * @param position WGS84 coordinates in degrees
 * @param radius Search viewport half-width in metres
 * @param category Use category search
 * @return One on success, zero on failure
 */
int
organicmaps_search(OrganicMapsEngine *engine, const char *query, const char *locale,
                   OrganicMapsCoordinate position,
                   double radius,
                   int category);

/**
 * Read the current result count.
 *
 * @param engine Engine on the main thread
 * @param count Number of places
 * @param done Nonzero when complete
 * @return One on success, zero on failure
 */
int
organicmaps_results(OrganicMapsEngine *engine, size_t *count, int *done);

/**
 * Read a query completion from the latest search batch.
 *
 * @param engine Active map engine
 * @param index suggestion index
 * @param text UTF-8 completion, empty past the last suggestion
 * @param capacity Output buffer size including the terminator
 * @return One on success, zero on failure
 */
int
organicmaps_suggestion(OrganicMapsEngine *engine, size_t index, char *text, size_t capacity);

/**
 * Read a search result.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param place Destination for place data
 * @return One on success, zero on failure
 */
int
organicmaps_place(OrganicMapsEngine *engine, size_t index, OrganicMapsPlace *place);

/**
 * Show a result on the map.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @return One on success, zero on failure
 */
int
organicmaps_select(OrganicMapsEngine *engine, size_t index);

/**
 * Cancel search and clear results.
 *
 * @param engine Engine on the main thread
 * @return One on success, zero on failure
 */
int
organicmaps_cancel_search(OrganicMapsEngine *engine);

/**
 * Reverse geocode a coordinate.
 *
 * @param engine Engine on the main thread
 * @param position WGS84 coordinates in degrees
 * @param text Destination for UTF-8 text
 * @param capacity Buffer size including terminator
 * @return One on success, zero on failure
 */
int
organicmaps_address(OrganicMapsEngine *engine, OrganicMapsCoordinate position, char *text,
                    size_t capacity);

/**
 * Build an offline route asynchronously.
 *
 * @param engine Engine on the main thread
 * @param points Start, optional stops and destination
 * @param count Number of coordinates
 * @param profile Mode of travel
 * @param avoid Combined avoidance flags
 * @return One on success, zero on failure
 */
int
organicmaps_route(OrganicMapsEngine *engine, const OrganicMapsCoordinate *points, size_t count,
                  OrganicMapsProfile profile,
                  unsigned avoid);

/**
 * Read route progress and result code.
 *
 * @param engine Engine on the main thread
 * @param route Route state
 * @return One on success, zero on failure
 */
int
organicmaps_route_status(OrganicMapsEngine *engine, OrganicMapsRoute *route);

/**
 * Read a vertex of the current route.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param point Destination for coordinates
 * @return One on success, zero on failure
 */
int
organicmaps_route_point(OrganicMapsEngine *engine, size_t index, OrganicMapsCoordinate *point);

/**
 * Read a region needed for routing.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param text Destination for UTF-8 text
 * @param capacity Buffer size including terminator
 * @return One on success, zero on failure
 */
int
organicmaps_missing(OrganicMapsEngine *engine, size_t index, char *text, size_t capacity);

/**
 * Begin navigation and automatic rerouting.
 *
 * @param engine Engine on the main thread
 * @return One on success, zero on failure
 */
int
organicmaps_follow(OrganicMapsEngine *engine);

/**
 * End navigation and remove the route.
 *
 * @param engine Engine on the main thread
 * @return One on success, zero on failure
 */
int
organicmaps_stop(OrganicMapsEngine *engine);

/**
 * Read turn guidance and refresh the lane snapshot.
 *
 * @param engine Engine on the main thread
 * @param info Destination for instructions
 * @return One on success, zero on failure
 */
int
organicmaps_guidance(OrganicMapsEngine *engine, OrganicMapsGuidance *info);

/**
 * Read a lane from the last guidance snapshot.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param lane Directions and recommended manoeuvre
 * @return One on success, zero on failure
 */
int
organicmaps_lane(OrganicMapsEngine *engine, size_t index, OrganicMapsLane *lane);

/**
 * Configure spoken guidance text.
 *
 * @param engine Engine on the main thread
 * @param locale voice language or NULL to disable
 * @return One on success, zero on failure
 */
int
organicmaps_voice(OrganicMapsEngine *engine, const char *locale);

/**
 * Consume the next pending spoken instruction.
 *
 * @param engine Engine on the main thread
 * @param streets Include street names
 * @param text Destination for UTF-8 text
 * @param capacity Buffer size including terminator
 * @return One for an instruction, zero when empty or on failure
 */
int
organicmaps_instruction(OrganicMapsEngine *engine, int streets, char *text, size_t capacity);

/**
 * Create or resize an offscreen Drape surface.
 *
 * @param engine Engine on the main thread
 * @param width Width in pixels
 * @param height Height in pixels
 * @param scale Visual scale
 * @return One on success, zero on failure
 */
int
organicmaps_display(OrganicMapsEngine *engine, unsigned width, unsigned height, double scale);

/**
 * Copy a new top-down BGRA frame.
 *
 * @param engine Engine on the main thread
 * @param pixels Destination buffer
 * @param bytes Buffer capacity
 * @param stride Bytes per row
 * @param serial Last received serial, initially zero
 * @return One for a new frame, zero when unchanged or on failure
 */
int
organicmaps_frame(OrganicMapsEngine *engine, void *pixels, size_t bytes, size_t stride,
                  uint64_t *serial);

/**
 * Move the camera.
 *
 * @param engine Engine on the main thread
 * @param position WGS84 coordinates in degrees
 * @param zoom Map zoom level from 1 to 20
 * @param animate Enable animation
 * @return One on success, zero on failure
 */
int
organicmaps_center(OrganicMapsEngine *engine, OrganicMapsCoordinate position, int zoom,
                   int animate);

/**
 * Scroll in pixels.
 *
 * @param engine Engine on the main thread
 * @param x Horizontal displacement
 * @param y Vertical displacement
 * @return One on success, zero on failure
 */
int
organicmaps_pan(OrganicMapsEngine *engine, double x, double y);

/**
 * Scale the map.
 *
 * @param engine Engine on the main thread
 * @param factor Positive multiplier
 * @param animate Enable animation
 * @return One on success, zero on failure
 */
int
organicmaps_zoom(OrganicMapsEngine *engine, double factor, int animate);

/**
 * Rotate the map.
 *
 * @param engine Engine on the main thread
 * @param degrees Azimuth in degrees
 * @param animate Enable animation
 * @return One on success, zero on failure
 */
int
organicmaps_rotate(OrganicMapsEngine *engine, double degrees, int animate);

/**
 * Select vehicle style and perspective.
 *
 * @param engine Engine on the main thread
 * @param night Use dark colours
 * @param perspective Enable perspective
 * @param buildings Enable 3D buildings
 * @return One on success, zero on failure
 */
int
organicmaps_style(OrganicMapsEngine *engine, int night, int perspective, int buildings);

/**
 * Cycle position tracking or stop following.
 *
 * @param engine Engine on the main thread
 * @param cycle Advance position mode if set, otherwise stop
 * @return One on success, zero on failure
 */
int
organicmaps_tracking(OrganicMapsEngine *engine, int cycle);

/**
 * Project onto the current viewport.
 *
 * @param engine Engine on the main thread
 * @param position WGS84 coordinates in degrees
 * @param pixel Destination in pixels
 * @return One on success, zero on failure
 */
int
organicmaps_screen(OrganicMapsEngine *engine, OrganicMapsCoordinate position,
                   OrganicMapsPoint *pixel);

/**
 * Unproject a screen position.
 *
 * @param engine Engine on the main thread
 * @param pixel Position in pixels
 * @param point Destination in degrees
 * @return One on success, zero on failure
 */
int
organicmaps_coordinate(OrganicMapsEngine *engine, OrganicMapsPoint pixel,
                       OrganicMapsCoordinate *point);

/**
 * Calculate the distance between two geographic positions.
 *
 * @param lat1 First latitude in degrees
 * @param lon1 First longitude in degrees
 * @param lat2 Second latitude in degrees
 * @param lon2 Second longitude in degrees
 * @return Distance in meters or NaN for invalid input
 */
double
organicmaps_distance(double lat1, double lon1, double lat2, double lon2);

/**
 * Set or remove a map pin.
 *
 * @param engine Engine on the main thread
 * @param point Position or NULL to clear
 * @return One on success, zero on failure
 */
int
organicmaps_marker(OrganicMapsEngine *engine, const OrganicMapsCoordinate *point);

/**
 * Snapshot registered local files including custom maps.
 *
 * @param engine Engine on the main thread
 * @param count Number of entries
 * @return One on success, zero on failure
 */
int
organicmaps_local_maps(OrganicMapsEngine *engine, size_t *count);

/**
 * Read a file from the local map snapshot.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param map File information
 * @return One on success, zero on failure
 */
int
organicmaps_local_map(OrganicMapsEngine *engine, size_t index, OrganicMapsLocalMap *map);

/**
 * Fit the viewport to a region.
 *
 * @param engine Engine on the main thread
 * @param id Region ID
 * @return One on success, zero on failure
 */
int
organicmaps_show_region(OrganicMapsEngine *engine, const char *id);

/**
 * Report loss of GPS reception.
 *
 * @param engine Engine on the main thread
 * @return One on success, zero on failure
 */
int
organicmaps_location_lost(OrganicMapsEngine *engine);

/**
 * Switch to an available route variant before navigation.
 *
 * @param engine Engine on the main thread
 * @param index variant index
 * @return One on success, zero on failure
 */
int
organicmaps_alternative(OrganicMapsEngine *engine, size_t index);

/**
 * Read the current map camera.
 *
 * @param engine Engine on the main thread
 * @param camera Viewport centre, zoom and angle in degrees
 * @return One on success, zero on failure
 */
int
organicmaps_camera(OrganicMapsEngine *engine, OrganicMapsCamera *camera);

/**
 * Forward a touch event to the map.
 *
 * @param engine Engine on the main thread
 * @param action Event type
 * @param first Primary pointer in pixels
 * @param second Optional second pointer for pinch or rotation
 * @return One on success, zero on failure
 */
int
organicmaps_touch(OrganicMapsEngine *engine, OrganicMapsTouch action, OrganicMapsPoint first,
                  const OrganicMapsPoint *second);

/**
 * Read the place currently selected by a tap or search.
 *
 * @param engine Engine on the main thread
 * @param place Selected location
 * @return One when a place is selected, otherwise zero
 */
int
organicmaps_selection(OrganicMapsEngine *engine, OrganicMapsPlace *place);

/**
 * Clear the current map selection.
 *
 * @param engine Engine on the main thread
 * @return One on success, zero on failure
 */
int
organicmaps_deselect(OrganicMapsEngine *engine);

/**
 * Register a listener on the GLib context.
 *
 * @param engine Engine on the main thread
 * @param callback Listener or NULL to disconnect
 * @param data Caller-owned context
 * @return One on success, zero on failure
 */
int
organicmaps_set_callback(OrganicMapsEngine *engine, OrganicMapsCallback callback, void *data);

/**
 * Read saved navigation preferences.
 *
 * @param engine Engine on the main thread
 * @param preferences Current settings
 * @return One on success, zero on failure
 */
int
organicmaps_preferences(OrganicMapsEngine *engine, OrganicMapsPreferences *preferences);

/**
 * Set distance and guidance units.
 *
 * @param engine Engine on the main thread
 * @param units Metric or imperial
 * @return One on success, zero on failure
 */
int
organicmaps_set_units(OrganicMapsEngine *engine, OrganicMapsUnits units);

/**
 * Set automatic navigation zoom.
 *
 * @param engine Engine on the main thread
 * @param enabled Nonzero to enable
 * @return One on success, zero on failure
 */
int
organicmaps_set_auto_zoom(OrganicMapsEngine *engine, int enabled);

/**
 * Set the speed camera warning policy.
 *
 * @param engine Engine on the main thread
 * @param mode Automatic, always or never
 * @return One on success, zero on failure
 */
int
organicmaps_set_speed_mode(OrganicMapsEngine *engine, OrganicMapsSpeedMode mode);

/**
 * Read the latest camera warning.
 *
 * @param engine Engine on the main thread
 * @param camera Current warning state with limit_kmh set to -1 for unknown limits
 * @return One on success, zero on failure
 */
int
organicmaps_speed_camera(OrganicMapsEngine *engine, OrganicMapsSpeedCamera *camera);

/**
 * Consume the current speed camera beep request.
 *
 * @param engine Engine on the main thread
 * @return One if the client should play a beep, zero otherwise
 */
int
organicmaps_speed_beep(OrganicMapsEngine *engine);

/**
 * Snapshot all normal turns on the current route.
 *
 * @param engine Engine on the main thread
 * @param count Number of entries
 * @return One on success, zero on failure
 */
int
organicmaps_manoeuvres(OrganicMapsEngine *engine, size_t *count);

/**
 * Read a turn from the last manoeuvre snapshot.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param turn Instruction and polyline vertex
 * @return One on success, zero on failure
 */
int
organicmaps_manoeuvre(OrganicMapsEngine *engine, size_t index, OrganicMapsManoeuvre *turn);

/**
 * Read the distance along the route from a snapshot turn to the destination.
 *
 * @param engine Active map engine
 * @param index turn in the last manoeuvre snapshot
 * @param meters Remaining road distance after this turn in metres
 * @return One on success, zero on failure
 */
int
organicmaps_manoeuvre_remaining(OrganicMapsEngine *engine, size_t index, double *meters);

/**
 * Snapshot the route elevation profile.
 *
 * @param engine Engine on the main thread
 * @param profile Sample count and total ascent and descent
 * @return One on success, zero on failure
 */
int
organicmaps_elevation(OrganicMapsEngine *engine, OrganicMapsElevation *profile);

/**
 * Read a point in the last elevation snapshot.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param sample Distance and elevation in metres
 * @return One on success, zero on failure
 */
int
organicmaps_sample(OrganicMapsEngine *engine, size_t index, OrganicMapsSample *sample);

/**
 * Count saved search requests.
 *
 * @param engine Engine on the main thread
 * @param count Number of entries
 * @return One on success, zero on failure
 */
int
organicmaps_history_count(OrganicMapsEngine *engine, size_t *count);

/**
 * Read a saved search request.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param locale Language destination
 * @param locale_capacity Language buffer size
 * @param text UTF-8 destination
 * @param capacity Destination size including terminator
 * @return One on success, zero on failure
 */
int
organicmaps_history_get(OrganicMapsEngine *engine, size_t index, char *locale,
                        size_t locale_capacity,
                        char *text,
                        size_t capacity);

/**
 * Save a completed search request.
 *
 * @param engine Engine on the main thread
 * @param locale Language code
 * @param query Search text
 * @return One on success, zero on failure
 */
int
organicmaps_history_add(OrganicMapsEngine *engine, const char *locale, const char *query);

/**
 * Remove all saved search requests.
 *
 * @param engine Engine on the main thread
 * @return One on success, zero on failure
 */
int
organicmaps_history_clear(OrganicMapsEngine *engine);

/**
 * Count search categories.
 *
 * @param engine Engine on the main thread
 * @param count Number of entries
 * @return One on success, zero on failure
 */
int
organicmaps_category_count(OrganicMapsEngine *engine, size_t *count);

/**
 * Read a category key and localized search phrase.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param locale Language code
 * @param key Category key destination
 * @param key_capacity Key buffer size
 * @param text UTF-8 destination
 * @param capacity Destination size including terminator
 * @return One on success, zero on failure
 */
int
organicmaps_category(OrganicMapsEngine *engine, size_t index, const char *locale, char *key,
                     size_t key_capacity,
                     char *text,
                     size_t capacity);

/**
 * Check initial loading and the most recent import.
 *
 * @param engine Engine on the main thread
 * @param ready Nonzero when collections can be read and edited
 * @param status Last file import state
 * @return One on success, zero on failure
 */
int
organicmaps_bookmarks_status(OrganicMapsEngine *engine, int *ready, OrganicMapsImport *status);

/**
 * Count bookmark categories.
 *
 * @param engine Engine on the main thread
 * @param count Number of entries
 * @return One on success, zero on failure
 */
int
organicmaps_group_count(OrganicMapsEngine *engine, size_t *count);

/**
 * Read a bookmark category by index.
 *
 * @param engine Engine on the main thread
 * @param index index
 * @param info Category metadata
 * @return One on success, zero on failure
 */
int
organicmaps_group(OrganicMapsEngine *engine, size_t index, OrganicMapsGroup *info);

/**
 * Create a bookmark category.
 *
 * @param engine Engine on the main thread
 * @param name Nonempty UTF-8 name
 * @param id New category ID
 * @return One on success, zero on failure
 */
int
organicmaps_group_create(OrganicMapsEngine *engine, const char *name, uint64_t *id);

/**
 * Rename a bookmark category.
 *
 * @param engine Engine on the main thread
 * @param group Bookmark category ID
 * @param name Nonempty UTF-8 name
 * @return One on success, zero on failure
 */
int
organicmaps_group_rename(OrganicMapsEngine *engine, uint64_t group, const char *name);

/**
 * Show or hide a bookmark category.
 *
 * @param engine Engine on the main thread
 * @param group Bookmark category ID
 * @param visible Nonzero to display
 * @return One on success, zero on failure
 */
int
organicmaps_group_visible(OrganicMapsEngine *engine, uint64_t group, int visible);

/**
 * Move a bookmark category to the trash.
 *
 * @param engine Engine on the main thread
 * @param group Bookmark category ID
 * @return One on success, zero on failure
 */
int
organicmaps_group_delete(OrganicMapsEngine *engine, uint64_t group);

/**
 * Read a bookmark by its category index.
 *
 * @param engine Engine on the main thread
 * @param group Bookmark category ID
 * @param index index
 * @param bookmark Bookmark details
 * @return One on success, zero on failure
 */
int
organicmaps_bookmark(OrganicMapsEngine *engine, uint64_t group, size_t index,
                     OrganicMapsBookmark *bookmark);

/**
 * Save a favourite in a category.
 *
 * @param engine Engine on the main thread
 * @param group Bookmark category ID
 * @param position WGS84 position in degrees
 * @param name Nonempty UTF-8 name
 * @param id New bookmark ID
 * @return One on success, zero on failure
 */
int
organicmaps_bookmark_add(OrganicMapsEngine *engine, uint64_t group,
                         OrganicMapsCoordinate position,
                         const char *name,
                         uint64_t *id);

/**
 * Rename a favourite.
 *
 * @param engine Engine on the main thread
 * @param id Bookmark ID
 * @param name Nonempty UTF-8 name
 * @return One on success, zero on failure
 */
int
organicmaps_bookmark_rename(OrganicMapsEngine *engine, uint64_t id, const char *name);

/**
 * Move a favourite to another category.
 *
 * @param engine Engine on the main thread
 * @param id Bookmark ID
 * @param group Bookmark category ID
 * @return One on success, zero on failure
 */
int
organicmaps_bookmark_move(OrganicMapsEngine *engine, uint64_t id, uint64_t group);

/**
 * Delete a saved favourite.
 *
 * @param engine Engine on the main thread
 * @param id Bookmark ID
 * @return One on success, zero on failure
 */
int
organicmaps_bookmark_delete(OrganicMapsEngine *engine, uint64_t id);

/**
 * Import a GPX or KML file.
 *
 * @param engine Engine on the main thread
 * @param path Readable file path, retained until import completes
 * @return One on success, zero on failure
 */
int
organicmaps_import(OrganicMapsEngine *engine, const char *path);

/**
 * Save a category to a GPX or KML file.
 *
 * @param engine Engine on the main thread
 * @param group Bookmark category ID
 * @param path Destination file with .gpx or .kml extension
 * @return One on success, zero on failure
 */
int
organicmaps_export(OrganicMapsEngine *engine, uint64_t group, const char *path);

#ifdef __cplusplus
}
#endif

#endif
