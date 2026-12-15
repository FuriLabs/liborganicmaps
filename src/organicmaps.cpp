/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Bardia Moshiri <bardia@furilabs.com>
 */

#include "organicmaps.h"
#include "private/display.h"
#include "private/runtime.h"
#include "platform/gui_thread.hpp"

#include "map/framework.hpp"
#include "storage/country_info_getter.hpp"
#include "map/api_mark_point.hpp"
#include "map/everywhere_search_params.hpp"
#include "routing/routing_options.hpp"
#include "routing/following_info.hpp"
#include "geometry/mercator.hpp"
#include "geometry/distance_on_sphere.hpp"
#include "platform/platform.hpp"
#include "platform/settings.hpp"
#include "search/displayed_categories.hpp"
#include "routing/speed_camera_manager.hpp"
#include "map/bookmark_helpers.hpp"
#include "map/track.hpp"
#include "drape_frontend/visual_params.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <filesystem>

struct OrganicMapsEngine {
    std::unique_ptr<QCoreApplication> application;
    EventQueue events{this};
    std::unique_ptr<EngineThread> worker;
    std::unique_ptr<DisplaySurface> display;
    storage::CountriesVec children, missing;
    std::vector<OrganicMapsLocalMap> local;
    std::vector<search::Result> places;
    std::vector<std::string> suggestions;
    std::deque<std::string> instructions;
    routing::turns::lanes::LanesInfo lanes;
    uint64_t generation = 0;
    bool done = true;
    int result = -1;
    float progress = 0;
    std::optional<ScreenBase> screen;
    double completion = -1;
    int seconds = -1;
    bool rebuilding = false;
    bool finished = false;
    int subscription = -1;
    OrganicMapsSpeedCamera camera{};
    bool beep = false;
    std::vector<OrganicMapsManoeuvre> turns;
    std::vector<double> remaining;
    std::vector<OrganicMapsSample> samples;
    bool bookmarks_ready = false;
    OrganicMapsImport imported = OM_IMPORT_IDLE;
    std::unique_ptr<Framework> framework;
};

namespace {
OrganicMapsEngine *active;
thread_local char error[512];

void
require(bool condition, const char *message = "Invalid argument")
{
    if (!condition)
        throw std::invalid_argument(message);
}

template<class F>
int
invoke_checked(OrganicMapsEngine *engine, F operation)
{
    error[0] = 0;

    try {
        require(engine && engine == active, "Invalid engine");
        require(QThread::currentThread() == QCoreApplication::instance()->thread(), "Wrong thread");
        engine->worker->run([&] { operation(*engine->framework); });
        return 1;
    } catch (const std::exception &e) {
        snprintf(error, sizeof error, "%s", e.what());
    } catch (...) {
        snprintf(error, sizeof error, "Organic Maps exception");
    }

    return 0;
}

template<size_t N>
void
copy(char (&out)[N], const std::string &value)
{
    size_t n = std::min(N - 1, value.size());
    while (n && n < value.size() && (value[n] & 0xc0) == 0x80)
        --n;

    memcpy(out, value.data(), n);
    out[n] = 0;
}

void
write_text(char *text, size_t capacity, const std::string &value)
{
    require(text && capacity > value.size(), "Buffer too small");
    memcpy(text, value.c_str(), value.size() + 1);
}

m2::PointD
project(OrganicMapsCoordinate p)
{
    require(std::abs(p.latitude) <= 90 && std::abs(p.longitude) <= 180);
    return mercator::FromLatLon(p.latitude, p.longitude);
}

OrganicMapsCoordinate
coordinate(m2::PointD p)
{
    auto ll = mercator::ToLatLon(p);
    return {ll.m_lat, ll.m_lon};
}

void
describe(storage::Storage &storage, const std::string &id, OrganicMapsRegion *region)
{
    require(region && storage.IsNode(id), "Unknown map region");
    storage::NodeAttrs attrs;
    storage.GetNodeAttrs(id, attrs);
    copy(region->id, id);
    copy(region->name, attrs.m_nodeLocalName);
    region->status = static_cast<OrganicMapsMapStatus>(attrs.m_status);
    region->error = static_cast<int>(attrs.m_error);
    region->leaf = storage.IsLeaf(id);
    region->size = attrs.m_mwmSize;
    region->installed = attrs.m_localMwmSize;
    region->download = attrs.m_downloadSize;
    region->received = attrs.m_downloadingProgress.m_bytesDownloaded;
    region->total = attrs.m_downloadingProgress.m_bytesTotal;
}

double
meters(const platform::Distance &distance)
{
    constexpr double factors[] = {1, 1000, 0.3048, 1609.344};
    return distance.IsValid() ? distance.GetDistance() * factors[static_cast<int>(distance.GetUnits())] : -1;
}
}

const char *
organicmaps_error(void)
{
    return error;
}

namespace {
void
navigation_changed(OrganicMapsEngine *engine)
{
    auto &manager = engine->framework->GetRoutingManager();
    bool rebuilding = manager.IsRouteRebuildingOnly();
    bool finished = manager.IsRouteFinished();
    if (rebuilding != engine->rebuilding || finished != engine->finished) {
        engine->rebuilding = rebuilding;
        engine->finished = finished;
        engine->events.notify(OM_EVENT_ROUTE | OM_EVENT_GUIDANCE);
    }

    if (!manager.IsRoutingFollowing())
        return;

    if (manager.GetSpeedCamManager().ShouldPlayBeepSignal()) {
        engine->beep = true;
        engine->events.notify(OM_EVENT_SPEED_CAMERA);
    }

    if (engine->camera.visible) {
        int exceeded = manager.IsSpeedCamLimitExceeded();
        if (engine->camera.exceeded != exceeded) {
            engine->camera.exceeded = exceeded;
            engine->events.notify(OM_EVENT_SPEED_CAMERA);
        }
    }

    routing::FollowingInfo info;
    manager.GetRouteFollowingInfo(info);
    if (info.IsValid() && (engine->completion != info.m_completionPercent || engine->seconds != info.m_time)) {
        engine->seconds = info.m_time;
        engine->completion = info.m_completionPercent;
        engine->events.notify(OM_EVENT_GUIDANCE);
    }
}

void
initialize(OrganicMapsEngine *state, const std::string &path, const std::string &maps)
{
    auto &platform = GetPlatform();
    platform.SetGuiThread(std::make_unique<EngineTasks>([state] { navigation_changed(state); }));
    platform.SetResourceDir(path);
    platform.SetSettingsDir(maps);
    platform.SetWritableDirForTests(maps);
    platform.SetupMeasurementSystem();
    state->framework = std::make_unique<Framework>(FrameworkParams{}, true);
    auto &fw = *state->framework;
    auto locale = QLocale().name().section('_', 0, 0).toStdString();
    fw.GetStorage().SetLocale(locale == "C" ? "en" : locale);
    fw.SetViewportListener([state](const ScreenBase &screen) {
        state->screen = screen;
        state->events.notify(OM_EVENT_VIEWPORT);
    });

    state->subscription = fw.GetStorage().Subscribe(
        [state](const auto &) { state->events.notify(OM_EVENT_STORAGE); },
        [state](const auto &, const auto &) { state->events.notify(OM_EVENT_STORAGE); });

    fw.GetBookmarkManager().SetAsyncLoadingCallbacks({
        [state] { state->bookmarks_ready = false; },
        [state] {
            state->bookmarks_ready = true;
            state->events.notify(OM_EVENT_BOOKMARKS);
            if (state->imported != OM_IMPORT_IDLE)
                state->events.notify(OM_EVENT_IMPORT);
        },

        [state](const std::string &, bool) { state->imported = OM_IMPORT_FAILED; },
        [state](const std::string &, bool) { state->imported = OM_IMPORT_OK; }
    });

    /* Bookmark creation needs a tile size before the first display exists. */
    df::VisualParams::Init(1.0, df::CalculateTileSize(1280, 720));
    fw.LoadBookmarks();

    auto &routing = fw.GetRoutingManager();
    routing.SetRouteBuildingListener([state](auto code, const auto &missing) {
        state->events.notify(OM_EVENT_ROUTE);
        state->result = static_cast<int>(code);
        state->missing.assign(missing.begin(), missing.end());
    });

    routing.SetRouteProgressListener([state](float progress) {
        state->progress = progress;
        state->events.notify(OM_EVENT_PROGRESS);
    });

    routing.SetRouteSpeedCamShowListener([state](const m2::PointD &point, double limit) {
        if (limit == routing::SpeedCameraOnRoute::kNoSpeedInfo)
            limit = -1;

        state->camera = {coordinate(point), limit, 1, 0};
        state->events.notify(OM_EVENT_SPEED_CAMERA);
    });

    routing.SetRouteSpeedCamsClearListener([state] {
        state->camera = {};
        state->beep = false;
        state->events.notify(OM_EVENT_SPEED_CAMERA);
    });
}

void
shutdown(OrganicMapsEngine *engine)
{
    engine->worker->run([&] {
        if (engine->framework && engine->subscription >= 0)
            engine->framework->GetStorage().Unsubscribe(engine->subscription);

        engine->framework.reset();
        engine->display.reset();
        GetPlatform().SetGuiThread(std::make_unique<platform::GuiThread>());
    });
}
}

OrganicMapsEngine *
organicmaps_create(const char *resources, const char *writable)
{
    namespace fs = std::filesystem;
    static int argc = 1;
    static char name[] = "liborganicmaps";
    static char *argv[] = {name, nullptr};
    error[0] = 0;

    try {
        require(!active, "Only one engine may be open");
        require(resources && writable && fs::is_directory(writable));
        auto data = fs::canonical(resources);
        for (auto file : {"classificator.txt", "countries.json", "types.txt", "packed_polygons.bin",
                          "drules_default.bin", "drules_vehicle.bin", "drules_outdoors.bin", "categories.txt"})
            require(fs::is_regular_file(data / file), "Incomplete Organic Maps resources");

        auto engine = std::make_unique<OrganicMapsEngine>();
        if (!QCoreApplication::instance())
            engine->application = std::make_unique<QCoreApplication>(argc, argv);

        require(QThread::currentThread() == QCoreApplication::instance()->thread(), "Wrong thread");
        auto maps = fs::canonical(writable).string() + "/";
        auto path = data.string() + "/";

        engine->worker = std::make_unique<EngineThread>();
        try {
            engine->worker->run([&] { initialize(engine.get(), path, maps); });
        } catch (...) {
            shutdown(engine.get());
            throw;
        }

        active = engine.release();
        return active;
    } catch (const std::exception &e) {
        snprintf(error, sizeof error, "%s", e.what());
    } catch (...) {
        snprintf(error, sizeof error, "Framework initialization failed");
    }

    return nullptr;
}

void
organicmaps_destroy(OrganicMapsEngine *engine)
{
    if (engine && engine == active && QThread::currentThread() == QCoreApplication::instance()->thread()) {
        engine->events.listen(nullptr, nullptr);
        shutdown(engine);
        active = nullptr;
        delete engine;
    }
}

int
organicmaps_region_at(OrganicMapsEngine *engine, OrganicMapsCoordinate position, OrganicMapsRegion *region)
{
    return invoke_checked(engine, [&](Framework &fw) {
        describe(fw.GetStorage(), fw.GetCountryInfoGetter().GetRegionCountryId(project(position)), region);
    });
}

int
organicmaps_region(OrganicMapsEngine *engine, const char *id, OrganicMapsRegion *region)
{
    return invoke_checked(engine, [&](Framework &fw) {
        auto &storage = fw.GetStorage();
        describe(storage, id ? id : storage.GetRootId(), region);
    });
}

int
organicmaps_children(OrganicMapsEngine *engine, const char *id, size_t *count)
{
    return invoke_checked(engine, [&](Framework &fw) {
        auto &storage = fw.GetStorage();
        auto parent = id ? id : storage.GetRootId();
        require(count && storage.IsNode(parent));
        engine->children.clear();
        storage.GetChildren(parent, engine->children);
        *count = engine->children.size();
    });
}

int
organicmaps_child(OrganicMapsEngine *engine, size_t index, OrganicMapsRegion *region)
{
    return invoke_checked(engine, [&](Framework &fw) {
        describe(fw.GetStorage(), engine->children.at(index), region);
    });
}

int
organicmaps_manage(OrganicMapsEngine *engine, const char *id, OrganicMapsMapAction action)
{
    return invoke_checked(engine, [&](Framework &fw) {
        auto &storage = fw.GetStorage();
        require(id && storage.IsNode(id) && id != storage.GetRootId());
        switch (action) {
        case OM_DOWNLOAD:
            storage.DownloadNode(id, false, false);
            break;
        case OM_UPDATE:
            storage.UpdateNode(id);
            break;
        case OM_CANCEL:
            storage.CancelDownloadNode(id);
            break;
        case OM_RETRY:
            storage.RetryDownloadNode(id);
            break;
        case OM_DELETE:
            storage.DeleteNode(id);
            break;
        default:
            require(false);
        }
    });
}

int
organicmaps_location(OrganicMapsEngine *engine, const OrganicMapsFix *fix)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fix && fix->timestamp > 0 && std::isfinite(fix->timestamp) &&
                std::isfinite(fix->accuracy) && std::isfinite(fix->speed) && std::isfinite(fix->bearing));
        project(fix->position);
        location::GpsInfo gps;
        gps.m_source = location::EGeoClue;
        gps.m_timestamp = fix->timestamp;
        gps.m_latitude = fix->position.latitude;
        gps.m_longitude = fix->position.longitude;
        gps.m_horizontalAccuracy = fix->accuracy < 0 ? 100 : fix->accuracy;
        gps.m_speed = fix->speed;
        gps.m_bearing = fix->bearing;
        fw.OnLocationUpdate(gps);
    });
}

int
organicmaps_compass(OrganicMapsEngine *engine, double degrees)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(std::isfinite(degrees));
        fw.OnCompassUpdate({degrees * M_PI / 180});
    });
}

int
organicmaps_search(OrganicMapsEngine *engine, const char *query, const char *locale,
                   OrganicMapsCoordinate position, double radius, int category)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(query && *query && locale && *locale && radius > 0 && radius <= 20000000);
        project(position);
        auto &api = fw.GetSearchAPI();
        auto generation = ++engine->generation;
        api.CancelAllSearches();
        engine->places.clear();
        engine->suggestions.clear();
        engine->done = false;
        api.OnViewportChanged(mercator::MetersToXY(position.longitude, position.latitude, radius, radius));
        search::EverywhereSearchParams params;
        params.m_query = query;
        params.m_inputLocale = locale;
        params.m_isCategory = category;
        params.m_onResults = [engine, generation](search::Results results) {
            if (generation != engine->generation)
                return;

            if (!results.IsEndMarker() || results.GetCount()) {
                engine->places.clear();
                engine->suggestions.clear();
                for (const auto &item : results) {
                    if (item.IsSuggest())
                        engine->suggestions.push_back(item.GetSuggestionString());
                    else if (item.HasPoint())
                        engine->places.push_back(item);
                }
            }

            engine->done = results.IsEndMarker();
            engine->events.notify(OM_EVENT_SEARCH);
        };

        if (!api.SearchEverywhere(std::move(params))) {
            engine->done = true;
            require(false, "Search rejected");
        }
    });
}

int
organicmaps_results(OrganicMapsEngine *engine, size_t *count, int *done)
{
    return invoke_checked(engine, [&](Framework &) {
        require(count && done);
        *count = engine->places.size();
        *done = engine->done;
    });
}

int
organicmaps_suggestion(OrganicMapsEngine *engine, size_t index, char *text, size_t capacity)
{
    return invoke_checked(engine, [&](Framework &) {
        require(text && capacity);
        if (index >= engine->suggestions.size()) {
            text[0] = 0;
            return;
        }
        write_text(text, capacity, engine->suggestions[index]);
    });
}

int
organicmaps_place(OrganicMapsEngine *engine, size_t index, OrganicMapsPlace *place)
{
    return invoke_checked(engine, [&](Framework &) {
        require(place);
        const auto &result = engine->places.at(index);
        place->position = coordinate(result.GetFeatureCenter());
        copy(place->name, result.GetString());
        copy(place->address, result.GetAddress());
    });
}

int
organicmaps_select(OrganicMapsEngine *engine, size_t index)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fw.IsDrapeEngineCreated());
        fw.ShowSearchResult(engine->places.at(index));
    });
}

int
organicmaps_cancel_search(OrganicMapsEngine *engine)
{
    return invoke_checked(engine, [&](Framework &fw) {
        ++engine->generation;
        fw.GetSearchAPI().CancelAllSearches();
        engine->events.notify(OM_EVENT_SEARCH);
        engine->places.clear();
        engine->suggestions.clear();
        engine->done = true;
    });
}

int
organicmaps_address(OrganicMapsEngine *engine, OrganicMapsCoordinate position, char *text, size_t capacity)
{
    return invoke_checked(engine, [&](Framework &fw) {
        write_text(text, capacity, fw.GetAddressAtPoint(project(position)).FormatAddress());
    });
}

int
organicmaps_car_avoidances(OrganicMapsEngine *engine, unsigned *avoid)
{
    return invoke_checked(engine, [&](Framework &) {
        require(avoid);
        *avoid = routing::RoutingOptions::LoadFromSettings(routing::VehicleType::Car).GetOptions();
    });
}

int
organicmaps_set_car_avoidances(OrganicMapsEngine *engine, unsigned avoid)
{
    return invoke_checked(engine, [&](Framework &) {
        using Options = routing::RoutingOptions;
        auto car = routing::VehicleType::Car;
        require(!(avoid & ~Options::GetSupportedOptions(car)), "Unsupported car route avoidance");
        Options::SaveToSettings(car, Options(avoid));
        engine->events.notify(OM_EVENT_SETTINGS);
    });
}

int
organicmaps_route(OrganicMapsEngine *engine, const OrganicMapsCoordinate *points, size_t count,
                  OrganicMapsProfile profile, unsigned avoid)
{
    return invoke_checked(engine, [&](Framework &fw) {
        using Router = routing::RouterType;
        using Options = routing::RoutingOptions;
        constexpr Router modes[] = {Router::Vehicle, Router::Bicycle, Router::Pedestrian, Router::Transit};
        require(points && count >= 2 && count <= RoutePointsLayout::kMaxRoutePointsCount);
        require(static_cast<unsigned>(profile) < std::size(modes));
        auto mode = modes[profile];
        auto vehicle = Options::GetVehicleType(mode);
        require(!avoid || (vehicle && !(avoid & ~Options::GetSupportedOptions(*vehicle))),
                "Unsupported route avoidance");

        for (size_t i = 0; i < count; ++i)
            project(points[i]);

        auto &manager = fw.GetRoutingManager();
        manager.CloseRouting(true);
        engine->result = -1;
        engine->progress = 0;
        engine->missing.clear();
        engine->instructions.clear();
        engine->lanes.clear();
        engine->turns.clear();
        engine->remaining.clear();
        engine->completion = -1;
        engine->samples.clear();
        engine->camera = {};
        engine->beep = false;
        engine->events.notify(OM_EVENT_ROUTE | OM_EVENT_SPEED_CAMERA);
        if (vehicle)
            Options::SaveToSettings(*vehicle, Options(avoid));

        manager.SetRouter(mode);

        auto add = [&](size_t i, RouteMarkType type) {
            RouteMarkData mark;
            mark.m_pointType = type;
            mark.m_position = project(points[i]);
            if (!manager.AddRoutePoint(std::move(mark), false)) {
                manager.CloseRouting(true);
                require(false, "Could not add waypoint");
            }
        };

        add(0, RouteMarkType::Start);
        add(count - 1, RouteMarkType::Finish);
        for (size_t i = 1; i + 1 < count; ++i)
            add(i, RouteMarkType::Intermediate);

        manager.BuildRoute();
    });
}

int
organicmaps_route_status(OrganicMapsEngine *engine, OrganicMapsRoute *route)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(route);
        auto &manager = fw.GetRoutingManager();
        route->building = manager.IsRouteRebuildingOnly() ||
                          (engine->result < 0 && manager.IsRouteBuilding());
        route->ready = manager.IsRouteBuilt() && manager.IsRouteValid();
        route->following = manager.IsRoutingFollowing();
        route->rebuilding = manager.IsRouteRebuildingOnly();
        route->finished = manager.IsRouteFinished();
        route->result = static_cast<OrganicMapsRouteResult>(engine->result);
        route->progress = engine->progress;
        route->points = manager.IsRouteValid() ? manager.GetRoutePolyline().GetPoints().size() : 0;
        route->missing = engine->missing.size();
    });
}

int
organicmaps_route_point(OrganicMapsEngine *engine, size_t index, OrganicMapsCoordinate *point)
{
    return invoke_checked(engine, [&](Framework &fw) {
        auto &manager = fw.GetRoutingManager();
        require(point && manager.IsRouteValid());
        *point = coordinate(manager.GetRoutePolyline().GetPoints().at(index));
    });
}

int
organicmaps_missing(OrganicMapsEngine *engine, size_t index, char *text, size_t capacity)
{
    return invoke_checked(engine, [&](Framework &) {
        write_text(text, capacity, engine->missing.at(index));
    });
}

int
organicmaps_follow(OrganicMapsEngine *engine)
{
    return invoke_checked(engine, [engine](Framework &fw) {
        auto &manager = fw.GetRoutingManager();
        require(fw.IsDrapeEngineCreated(), "Create a display before following a route");
        require(manager.IsRouteBuilt() && manager.IsRouteValid(), "Route is not ready");
        manager.FollowRoute();
        require(manager.IsRoutingFollowing(), "Unable to follow route");
        engine->events.notify(OM_EVENT_ROUTE | OM_EVENT_GUIDANCE);
    });
}

int
organicmaps_stop(OrganicMapsEngine *engine)
{
    return invoke_checked(engine, [&](Framework &fw) {
        fw.GetRoutingManager().CloseRouting(true);
        engine->instructions.clear();
        engine->lanes.clear();
        engine->turns.clear();
        engine->remaining.clear();
        engine->completion = -1;
        engine->samples.clear();
        engine->camera = {};
        engine->beep = false;
        engine->events.notify(OM_EVENT_ROUTE | OM_EVENT_SPEED_CAMERA);
        engine->missing.clear();
        engine->result = -1;
        engine->progress = 0;
    });
}

int
organicmaps_guidance(OrganicMapsEngine *engine, OrganicMapsGuidance *info)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(info && fw.GetRoutingManager().IsRouteValid());
        routing::FollowingInfo state;
        fw.GetRoutingManager().GetRouteFollowingInfo(state);
        require(state.IsValid(), "Guidance unavailable");
        info->remaining_m = meters(state.m_distToTarget);
        info->turn_m = meters(state.m_distToTurn);
        info->seconds = state.m_time;
        info->completion = state.m_completionPercent;
        info->speed_limit_mps = state.m_speedLimitMps;
        info->exit_number = state.m_exitNum;
        copy(info->turn, DebugPrint(state.m_turn));
        copy(info->next_turn, DebugPrint(state.m_nextTurn));
        copy(info->pedestrian_turn, DebugPrint(state.m_pedestrianTurn));
        copy(info->street, state.m_currentStreetName);
        copy(info->next_street, state.m_nextStreetName);
        copy(info->following_street, state.m_nextNextStreetName);
        engine->lanes = std::move(state.m_lanes);
        info->lanes = engine->lanes.size();
    });
}

int
organicmaps_lane(OrganicMapsEngine *engine, size_t index, OrganicMapsLane *lane)
{
    return invoke_checked(engine, [&](Framework &) {
        require(lane);
        const auto &item = engine->lanes.at(index);
        copy(lane->ways, DebugPrint(item.laneWays));
        copy(lane->recommended, DebugPrint(item.recommendedWay));
    });
}

int
organicmaps_voice(OrganicMapsEngine *engine, const char *locale)
{
    return invoke_checked(engine, [&](Framework &fw) {
        auto &manager = fw.GetRoutingManager();
        require(!locale || (*locale && std::string(locale).find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == std::string::npos));
        engine->instructions.clear();
        if (locale)
            manager.SetTurnNotificationsLocale(locale);

        manager.EnableTurnNotifications(locale != nullptr);
    });
}

int
organicmaps_instruction(OrganicMapsEngine *engine, int streets, char *text, size_t capacity)
{
    bool available = false;
    return invoke_checked(engine, [&](Framework &fw) {
        auto &manager = fw.GetRoutingManager();
        if (engine->instructions.empty() && manager.IsRoutingFollowing() && manager.AreTurnNotificationsEnabled()) {
            std::vector<std::string> messages;
            manager.GenerateNotifications(messages, streets);
            engine->instructions.assign(messages.begin(), messages.end());
        }

        if (!engine->instructions.empty()) {
            write_text(text, capacity, engine->instructions.front());
            engine->instructions.pop_front();
            available = true;
        }
    }) && available;
}

int
organicmaps_display(OrganicMapsEngine *engine, unsigned width, unsigned height, double scale)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(width && height && width <= 8192 && height <= 8192 && scale >= 0.5 && scale <= 8);
        auto display = create_display(width, height, [engine](uint64_t serial) {
            engine->events.notify(OM_EVENT_FRAME, serial);
        });

        Framework::DrapeCreationParams params;
        params.m_visualScale = scale;
        params.m_surfaceWidth = width;
        params.m_surfaceHeight = height;

        gui::Skin skin(gui::ResolveGuiSkinFile("default"), scale);
        skin.Resize(width, height);
        skin.ForEach([&](gui::EWidget widget, const gui::Position &pos) {
            params.m_widgetsInitInfo[widget] = pos;
        });

        fw.DestroyDrapeEngine();
        engine->screen.reset();
        engine->display = std::move(display);
        fw.CreateDrapeEngine(make_ref(engine->display.get()), std::move(params));
    });
}

int
organicmaps_frame(OrganicMapsEngine *engine, void *pixels, size_t bytes, size_t stride, uint64_t *serial)
{
    bool fresh = false;
    return invoke_checked(engine, [&](Framework &) {
        require(engine->display && pixels && serial);
        fresh = engine->display->read(pixels, bytes, stride, *serial);
        if (fresh)
            engine->events.consumed(*serial);
    }) && fresh;
}

int
organicmaps_center(OrganicMapsEngine *engine, OrganicMapsCoordinate position, int zoom, int animate)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fw.IsDrapeEngineCreated() && zoom >= 1 && zoom <= 20);
        auto center = project(position);
        fw.StopLocationFollow();
        fw.SetViewportCenter(center, zoom, animate);
    });
}

int
organicmaps_pan(OrganicMapsEngine *engine, double x, double y)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fw.IsDrapeEngineCreated() && std::isfinite(x) && std::isfinite(y));
        fw.StopLocationFollow();
        fw.Scroll(x, y);
    });
}

int
organicmaps_zoom(OrganicMapsEngine *engine, double factor, int animate)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fw.IsDrapeEngineCreated() && std::isfinite(factor) && factor > 0);
        fw.Scale(factor, animate);
    });
}

int
organicmaps_rotate(OrganicMapsEngine *engine, double degrees, int animate)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fw.IsDrapeEngineCreated() && std::isfinite(degrees));
        fw.Rotate(degrees * M_PI / 180, animate);
    });
}

int
organicmaps_style(OrganicMapsEngine *engine, int night, int perspective, int buildings)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fw.IsDrapeEngineCreated());
        fw.SetMapStyle(night ? MapStyleVehicleDark : MapStyleVehicleLight);
        fw.Allow3dMode(perspective, buildings);

        if (perspective)
            fw.GetDrapeEngine()->EnablePerspective();
    });
}

int
organicmaps_tracking(OrganicMapsEngine *engine, int cycle)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fw.IsDrapeEngineCreated());

        if (cycle)
            fw.SwitchMyPositionNextMode();
        else
            fw.StopLocationFollow();
    });
}

int
organicmaps_screen(OrganicMapsEngine *engine, OrganicMapsCoordinate position, OrganicMapsPoint *pixel)
{
    return invoke_checked(engine, [&](Framework &) {
        require(pixel && engine->screen);
        const auto &screen = *engine->screen;
        auto p = screen.PtoP3d(screen.GtoP(project(position)));
        *pixel = {p.x, p.y};
    });
}

int
organicmaps_coordinate(OrganicMapsEngine *engine, OrganicMapsPoint pixel, OrganicMapsCoordinate *point)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(point && engine->screen && std::isfinite(pixel.x) && std::isfinite(pixel.y));
        *point = coordinate(fw.P3dtoG({pixel.x, pixel.y}));
    });
}

double
organicmaps_distance(double lat1, double lon1, double lat2, double lon2)
{
    if (!(lat1 >= -90 && lat1 <= 90 && lon1 >= -180 && lon1 <= 180 &&
          lat2 >= -90 && lat2 <= 90 && lon2 >= -180 && lon2 <= 180))
        return NAN;

    return ms::DistanceOnEarth(lat1, lon1, lat2, lon2);
}

int
organicmaps_marker(OrganicMapsEngine *engine, const OrganicMapsCoordinate *point)
{
    return invoke_checked(engine, [&](Framework &fw) {
        auto position = point ? project(*point) : m2::PointD{};
        auto session = fw.GetBookmarkManager().GetEditSession();
        session.ClearGroup(UserMark::API);

        if (point)
            session.CreateUserMark<ApiMarkPoint>(position);
    });
}

int
organicmaps_local_maps(OrganicMapsEngine *engine, size_t *count)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(count);
        std::vector<storage::LocalFilePtr> files;
        fw.GetStorage().GetLocalMaps(files);
        engine->local.clear();

        for (const auto &file : files) {
            OrganicMapsLocalMap map{};
            copy(map.id, file->GetCountryName());
            map.version = file->GetVersion();
            map.bytes = file->GetSize(MapFileType::Map);
            engine->local.push_back(map);
        }

        *count = engine->local.size();
    });
}

int
organicmaps_local_map(OrganicMapsEngine *engine, size_t index, OrganicMapsLocalMap *map)
{
    return invoke_checked(engine, [&](Framework &) {
        require(map);
        *map = engine->local.at(index);
    });
}

int
organicmaps_show_region(OrganicMapsEngine *engine, const char *id)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(fw.IsDrapeEngineCreated() && id && fw.GetStorage().IsNode(id));
        fw.ShowNode(id);
    });
}

int
organicmaps_location_lost(OrganicMapsEngine *engine)
{
    return invoke_checked(engine, [](Framework &fw) { fw.OnLocationError(location::ETimeout); });
}

int
organicmaps_alternative(OrganicMapsEngine *engine, size_t index)
{
    return invoke_checked(engine, [&](Framework &fw) {
        auto &manager = fw.GetRoutingManager();
        require(manager.IsRouteValid() && !manager.IsRoutingFollowing() &&
                manager.SwapActiveAlternative(index), "Alternative unavailable");
    });
}

int
organicmaps_camera(OrganicMapsEngine *engine, OrganicMapsCamera *camera)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(camera && engine->screen);
        camera->center = coordinate(fw.GetViewportCenter());
        camera->zoom = fw.GetDrawScale();
        camera->degrees = engine->screen->GetAngle() * 180 / M_PI;
    });
}

int
organicmaps_touch(OrganicMapsEngine *engine, OrganicMapsTouch action, OrganicMapsPoint first,
                  const OrganicMapsPoint *second)
{
    return invoke_checked(engine, [&](Framework &fw) {
        using Event = df::TouchEvent;
        constexpr Event::ETouchType types[] = {Event::TOUCH_DOWN, Event::TOUCH_MOVE,
                                               Event::TOUCH_UP, Event::TOUCH_CANCEL};
        require(fw.IsDrapeEngineCreated() && static_cast<unsigned>(action) < std::size(types));
        auto touch = [](OrganicMapsPoint p, int id) {
            require(std::isfinite(p.x) && std::isfinite(p.y));
            return df::Touch{{float(p.x), float(p.y)}, id};
        };

        Event event;
        event.SetTouchType(types[action]);
        event.SetFirstTouch(touch(first, 0));

        if (second)
            event.SetSecondTouch(touch(*second, 1));

        fw.TouchEvent(event);
    });
}

int
organicmaps_selection(OrganicMapsEngine *engine, OrganicMapsPlace *place)
{
    bool selected = false;
    return invoke_checked(engine, [&](Framework &fw) {
        require(place);
        if (fw.HasPlacePageInfo()) {
            const auto &info = fw.GetCurrentPlacePageInfo();
            place->position = coordinate(info.GetMercator());
            copy(place->name, info.GetTitle());
            copy(place->address, info.GetAddress());
            selected = true;
        }
    }) && selected;
}

int
organicmaps_deselect(OrganicMapsEngine *engine)
{
    return invoke_checked(engine, [](Framework &fw) {
        if (fw.HasPlacePageInfo())
            fw.DeactivateMapSelection();
    });
}

int
organicmaps_set_callback(OrganicMapsEngine *engine, OrganicMapsCallback callback, void *data)
{
    return invoke_checked(engine, [&](Framework &) {
        engine->events.listen(callback, data);
    });
}

int
organicmaps_preferences(OrganicMapsEngine *engine, OrganicMapsPreferences *preferences)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(preferences);
        auto &camera = fw.GetRoutingManager().GetSpeedCamManager();
        preferences->speed_mode = static_cast<OrganicMapsSpeedMode>(camera.GetMode());
        preferences->units = static_cast<OrganicMapsUnits>(measurement_utils::GetMeasurementUnits());
        preferences->auto_zoom = fw.LoadAutoZoom();
    });
}

int
organicmaps_set_units(OrganicMapsEngine *engine, OrganicMapsUnits units)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(units == OM_METRIC || units == OM_IMPERIAL);
        settings::Set(settings::kMeasurementUnits, static_cast<measurement_utils::Units>(units));
        fw.SetupMeasurementSystem();
        engine->events.notify(OM_EVENT_SETTINGS);
    });
}

int
organicmaps_set_auto_zoom(OrganicMapsEngine *engine, int enabled)
{
    return invoke_checked(engine, [&](Framework &fw) {
        fw.SaveAutoZoom(enabled);
        fw.AllowAutoZoom(enabled);
        engine->events.notify(OM_EVENT_SETTINGS);
    });
}

int
organicmaps_set_speed_mode(OrganicMapsEngine *engine, OrganicMapsSpeedMode mode)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(mode >= OM_SPEED_AUTO && mode <= OM_SPEED_NEVER);
        auto &camera = fw.GetRoutingManager().GetSpeedCamManager();
        camera.SetMode(static_cast<routing::SpeedCameraManagerMode>(mode));

        if (mode == OM_SPEED_NEVER) {
            engine->beep = false;
            engine->camera = {};
            engine->events.notify(OM_EVENT_SPEED_CAMERA);
        }

        engine->events.notify(OM_EVENT_SETTINGS);
    });
}

int
organicmaps_speed_camera(OrganicMapsEngine *engine, OrganicMapsSpeedCamera *camera)
{
    return invoke_checked(engine, [&](Framework &) {
        require(camera);
        *camera = engine->camera;
    });
}

int
organicmaps_speed_beep(OrganicMapsEngine *engine)
{
    bool play = false;
    return invoke_checked(engine, [&](Framework &) {
        play = std::exchange(engine->beep, false);
    }) && play;
}

int
organicmaps_manoeuvres(OrganicMapsEngine *engine, size_t *count)
{
    return invoke_checked(engine, [&](Framework &fw) {
        auto &manager = fw.GetRoutingManager();
        require(count && manager.IsRouteValid(), "No route available");
        const auto &points = manager.GetRoutePolyline().GetPoints();
        engine->turns.clear();
        engine->remaining.clear();

        for (const auto &item : manager.GetTurnsOnRouteForTests()) {
            OrganicMapsManoeuvre turn{};
            turn.vertex = item.m_index;
            turn.position = coordinate(points.at(turn.vertex));
            turn.exit_number = item.m_exitNum;
            copy(turn.turn, DebugPrint(item.m_turn));
            copy(turn.pedestrian_turn, DebugPrint(item.m_pedestrianTurn));
            engine->turns.push_back(turn);
        }

        engine->remaining.resize(engine->turns.size());
        size_t vertex = points.size();
        double distance = 0;

        for (size_t i = engine->turns.size(); i > 0; --i) {
            while (vertex > engine->turns[i - 1].vertex + 1) {
                --vertex;
                distance += mercator::DistanceOnEarth(points[vertex - 1], points[vertex]);
            }

            engine->remaining[i - 1] = distance;
        }

        *count = engine->turns.size();
    });
}

int
organicmaps_manoeuvre(OrganicMapsEngine *engine, size_t index, OrganicMapsManoeuvre *turn)
{
    return invoke_checked(engine, [&](Framework &) {
        require(turn);
        *turn = engine->turns.at(index);
    });
}

int
organicmaps_manoeuvre_remaining(OrganicMapsEngine *engine, size_t index, double *meters)
{
    return invoke_checked(engine, [&](Framework &) {
        require(meters);
        *meters = engine->remaining.at(index);
    });
}

int
organicmaps_elevation(OrganicMapsEngine *engine, OrganicMapsElevation *profile)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(profile && fw.GetRoutingManager().IsRouteValid());
        engine->samples.clear();
        *profile = {};

        auto data = fw.GetRoutingManager().GetRouteElevationData();
        if (!data)
            return;

        data->m_elevationInfo.ForEachPoint([&](double distance, double altitude) {
            engine->samples.push_back({distance, altitude});
        });

        profile->count = engine->samples.size();
        profile->ascent_m = data->m_statistics.m_ascent;
        profile->descent_m = data->m_statistics.m_descent;
    });
}

int
organicmaps_sample(OrganicMapsEngine *engine, size_t index, OrganicMapsSample *sample)
{
    return invoke_checked(engine, [&](Framework &) {
        require(sample);
        *sample = engine->samples.at(index);
    });
}

int
organicmaps_history_count(OrganicMapsEngine *engine, size_t *count)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(count);
        *count = fw.GetSearchAPI().GetLastSearchQueries().size();
    });
}

int
organicmaps_history_get(OrganicMapsEngine *engine, size_t index, char *locale,
                        size_t locale_capacity, char *text, size_t capacity)
{
    return invoke_checked(engine, [&](Framework &fw) {
        const auto &queries = fw.GetSearchAPI().GetLastSearchQueries();
        require(index < queries.size());
        const auto &query = *std::next(queries.begin(), index);
        write_text(locale, locale_capacity, query.first);
        write_text(text, capacity, query.second);
    });
}

int
organicmaps_history_add(OrganicMapsEngine *engine, const char *locale, const char *query)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(locale && *locale && query && *query && strlen(locale) < 256 && strlen(query) < 65536);
        fw.GetSearchAPI().SaveSearchQuery({locale, query});
        engine->events.notify(OM_EVENT_HISTORY);
    });
}

int
organicmaps_history_clear(OrganicMapsEngine *engine)
{
    return invoke_checked(engine, [&](Framework &fw) {
        fw.GetSearchAPI().ClearSearchHistory();
        engine->events.notify(OM_EVENT_HISTORY);
    });
}

int
organicmaps_category_count(OrganicMapsEngine *engine, size_t *count)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(count);
        *count = fw.GetDisplayedCategories().GetKeys().size();
    });
}

int
organicmaps_category(OrganicMapsEngine *engine, size_t index, const char *locale, char *key,
                     size_t key_capacity, char *text, size_t capacity)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(locale && *locale);
        const auto &categories = fw.GetDisplayedCategories();
        const auto &id = categories.GetKeys().at(index);
        std::string phrase, fallback;
        categories.ForEachSynonym(id, [&](const auto &name, std::string_view language) {
            if (language == locale && phrase.empty())
                phrase = name;

            if (language == "en" && fallback.empty())
                fallback = name;
        });

        write_text(key, key_capacity, id);
        if (phrase.empty())
            phrase = fallback.empty() ? id : fallback;

        write_text(text, capacity, phrase);
    });
}

namespace {
BookmarkManager &
bookmarks(OrganicMapsEngine *engine)
{
    require(engine->bookmarks_ready, "Bookmark loading in progress");
    return engine->framework->GetBookmarkManager();
}

BookmarkManager &
collection(OrganicMapsEngine *engine, uint64_t group)
{
    auto &manager = bookmarks(engine);
    require(manager.HasBmCategory(group), "Unknown bookmark category");
    return manager;
}

const Bookmark &
favourite(OrganicMapsEngine *engine, uint64_t id)
{
    auto &manager = bookmarks(engine);
    require(manager.IsBookmark(id) && manager.HasBookmark(id), "Unknown bookmark");
    return *manager.GetBookmark(id);
}

FileType
format(const char *path)
{
    require(path && *path);
    auto type = GetFileType(path);
    require(type == FileType::Kml || type == FileType::Gpx, "Expected a .kml or .gpx path");
    return *type;
}
}

int
organicmaps_bookmarks_status(OrganicMapsEngine *engine, int *ready, OrganicMapsImport *status)
{
    return invoke_checked(engine, [&](Framework &) {
        require(ready && status);
        *ready = engine->bookmarks_ready;
        *status = engine->imported;
    });
}

int
organicmaps_group_count(OrganicMapsEngine *engine, size_t *count)
{
    return invoke_checked(engine, [&](Framework &) {
        require(count);
        *count = bookmarks(engine).GetBmGroupsCount();
    });
}

int
organicmaps_group(OrganicMapsEngine *engine, size_t index, OrganicMapsGroup *info)
{
    return invoke_checked(engine, [&](Framework &) {
        require(info);
        auto &manager = bookmarks(engine);
        auto id = manager.GetUnsortedBmGroupsIdList().at(index);
        info->id = id;
        copy(info->name, manager.GetCategoryName(id));
        info->bookmarks = manager.GetUserMarkIds(id).size();
        info->tracks = manager.GetTrackIds(id).size();
        info->areas = manager.GetAreaIds(id).size();
        info->visible = manager.IsVisible(id);
    });
}

int
organicmaps_group_create(OrganicMapsEngine *engine, const char *name, uint64_t *id)
{
    return invoke_checked(engine, [&](Framework &) {
        require(name && *name && id);
        *id = bookmarks(engine).CreateBookmarkCategory(name);
        require(*id != kml::kInvalidMarkGroupId, "Cannot create bookmark category");
        engine->events.notify(OM_EVENT_BOOKMARKS);
    });
}

int
organicmaps_group_rename(OrganicMapsEngine *engine, uint64_t group, const char *name)
{
    return invoke_checked(engine, [&](Framework &) {
        require(name && *name);
        collection(engine, group).GetEditSession().SetCategoryName(group, name);
        engine->events.notify(OM_EVENT_BOOKMARKS);
    });
}

int
organicmaps_group_visible(OrganicMapsEngine *engine, uint64_t group, int visible)
{
    return invoke_checked(engine, [&](Framework &) {
        collection(engine, group).GetEditSession().SetIsVisible(group, visible);
        engine->events.notify(OM_EVENT_BOOKMARKS);
    });
}

int
organicmaps_group_delete(OrganicMapsEngine *engine, uint64_t group)
{
    return invoke_checked(engine, [&](Framework &) {
        auto &manager = collection(engine, group);
        require(manager.GetEditSession().DeleteBmCategory(group, false), "Cannot remove category");
        engine->events.notify(OM_EVENT_BOOKMARKS);
    });
}

int
organicmaps_bookmark(OrganicMapsEngine *engine, uint64_t group, size_t index,
                     OrganicMapsBookmark *bookmark)
{
    return invoke_checked(engine, [&](Framework &) {
        require(bookmark);
        auto &manager = collection(engine, group);
        const auto &ids = manager.GetUserMarkIds(group);
        require(index < ids.size());
        auto id = *std::next(ids.begin(), index);
        const auto &item = favourite(engine, id);
        bookmark->id = id;
        bookmark->group = group;
        bookmark->position = coordinate(item.GetData().m_point);
        copy(bookmark->name, item.GetPreferredName());
    });
}

int
organicmaps_bookmark_add(OrganicMapsEngine *engine, uint64_t group, OrganicMapsCoordinate position,
                         const char *name, uint64_t *id)
{
    return invoke_checked(engine, [&](Framework &fw) {
        require(name && *name && id);
        auto &manager = collection(engine, group);
        kml::BookmarkData data;
        data.m_point = project(position);
        data.m_color = fw.LastEditedBMColor();
        kml::SetDefaultStr(data.m_name, name);
        auto session = manager.GetEditSession();
        auto *item = session.CreateBookmark(std::move(data), group);
        require(item, "Cannot create bookmark");
        *id = item->GetId();
        engine->events.notify(OM_EVENT_BOOKMARKS);
    });
}

int
organicmaps_bookmark_rename(OrganicMapsEngine *engine, uint64_t id, const char *name)
{
    return invoke_checked(engine, [&](Framework &) {
        require(name && *name);
        favourite(engine, id);
        auto session = bookmarks(engine).GetEditSession();
        session.GetBookmarkForEdit(id)->SetCustomName(name);
        engine->events.notify(OM_EVENT_BOOKMARKS);
    });
}

int
organicmaps_bookmark_move(OrganicMapsEngine *engine, uint64_t id, uint64_t group)
{
    return invoke_checked(engine, [&](Framework &) {
        auto &manager = collection(engine, group);
        auto previous = favourite(engine, id).GetGroupId();

        if (previous != group) {
            manager.GetEditSession().DetachBookmark(id, previous);
            manager.GetEditSession().AttachBookmark(id, group);
            manager.SetLastEditedBmCategory(group);
            engine->events.notify(OM_EVENT_BOOKMARKS);
        }
    });
}

int
organicmaps_bookmark_delete(OrganicMapsEngine *engine, uint64_t id)
{
    return invoke_checked(engine, [&](Framework &fw) {
        favourite(engine, id);
        fw.DeleteBookmarksAndTracks({id}, {});
        engine->events.notify(OM_EVENT_BOOKMARKS);
    });
}

int
organicmaps_import(OrganicMapsEngine *engine, const char *path)
{
    return invoke_checked(engine, [&](Framework &) {
        format(path);
        require(std::filesystem::is_regular_file(path), "File not found");
        auto &manager = bookmarks(engine);
        manager.LoadBookmark(std::filesystem::absolute(path).string(), false);
        engine->bookmarks_ready = false;
        engine->imported = OM_IMPORT_PENDING;
    });
}

int
organicmaps_export(OrganicMapsEngine *engine, uint64_t group, const char *path)
{
    return invoke_checked(engine, [&](Framework &) {
        auto type = format(path);
        auto &manager = collection(engine, group);
        kml::FileData data;
        data.m_categoryData = manager.GetCategoryData(group);

        for (auto id : manager.GetUserMarkIds(group))
            data.m_bookmarksData.push_back(manager.GetBookmark(id)->GetData());

        for (auto id : manager.GetTrackIds(group))
            data.m_tracksData.push_back(manager.GetTrack(id)->GetData());

        for (auto id : manager.GetAreaIds(group))
            data.m_areasData.push_back(*manager.GetArea(id));

        require(SaveKmlFileSafe(data, path, type), "Cannot export bookmark category");
    });
}
