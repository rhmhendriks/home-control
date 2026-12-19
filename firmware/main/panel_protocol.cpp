#include "panel_protocol.h"

#include "cJSON.h"
#include <cstring>
#include <memory>

namespace {
/** Match ASCII alphanumerics without locale-dependent character classes. */
bool alnum(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/** Uppercase an ASCII letter without locale dependencies. */
char ascii_upper(char c) {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - ('a' - 'A')) : c;
}

/** Check whether character belongs to the unambiguous pairing code alphabet. */
bool pairing_char(char c) {
    constexpr char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    return c != '\0' && std::strchr(alphabet, c) != nullptr;
}

/** Limit JSON nesting before the recursive cJSON parser runs. */
bool bounded_depth(const char *body) {
    if (!body) return false;
    unsigned depth = 0;
    bool quoted = false;
    bool escaped = false;
    for (const char *p = body; *p; ++p) {
        if (quoted) {
            if (!escaped && *p == '"') quoted = false;
            escaped = !escaped && *p == '\\';
        } else if (*p == '"') {
            quoted = true;
        } else if (*p == '[' || *p == '{') {
            if (++depth > 8) return false;
        } else if (*p == ']' || *p == '}') {
            if (depth == 0) return false;
            --depth;
        }
    }
    return depth == 0 && !quoted;
}

using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

/** Parse a JSON object, rejecting trailing data and non-object roots. */
Json parse(const char *body) {
    Json root(nullptr, cJSON_Delete);
    if (bounded_depth(body)) {
        root.reset(cJSON_ParseWithLengthOpts(body, std::strlen(body) + 1, nullptr, true));
        if (!cJSON_IsObject(root.get())) root.reset();
    }
    return root;
}

/** Read a string field, returning nullptr for missing or non-string values. */
const char *value(const cJSON *object, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, key));
}

/** Read a boolean field, returning false when missing or non-boolean. */
bool flag(const cJSON *object, const char *key) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(object, key));
}

/** Copy a UTF-8 display string without cutting through a multibyte sequence. */
template <size_t Size>
void text(char (&out)[Size], const char *in) {
    if (!in) {
        out[0] = '\0';
        return;
    }
    size_t length = strnlen(in, Size - 1);
    while (length && (static_cast<unsigned char>(in[length]) & 0xC0) == 0x80) --length;
    std::memcpy(out, in, length);
    out[length] = '\0';
}

/** Parse a "#RRGGBB" hex color string into 0xRRGGBB, falling back if invalid. */
uint32_t parse_hex_color(const char *s, uint32_t fallback) {
    if (!s || s[0] != '#' || std::strlen(s) != 7) return fallback;
    uint32_t val = 0;
    for (int i = 1; i <= 6; ++i) {
        const char c = s[i];
        uint32_t d = 0;
        if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(10 + (c - 'a'));
        else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(10 + (c - 'A'));
        else return fallback;
        val = (val << 4) | d;
    }
    return val;
}

/** Decode a HomeWizard-style energy gauge (hero, solar_ring, secondary ring, or bar). */
bool parse_energy_gauge(const cJSON *node, PanelEnergyGauge &out, uint32_t default_color) {
    if (!cJSON_IsObject(node)) return false;
    out = {};
    text(out.id, value(node, "id"));
    text(out.name, value(node, "name"));
    text(out.state, value(node, "state"));
    text(out.unit, value(node, "unit"));
    text(out.scope, value(node, "scope"));
    const cJSON *num = cJSON_GetObjectItemCaseSensitive(node, "numeric");
    if (cJSON_IsNumber(num)) {
        out.has_numeric = true;
        out.numeric = static_cast<float>(num->valuedouble);
    }
    const cJSON *goal = cJSON_GetObjectItemCaseSensitive(node, "goal");
    out.goal = (cJSON_IsNumber(goal) && goal->valuedouble > 0.0) ? static_cast<float>(goal->valuedouble) : 100.0f;
    const cJSON *prog = cJSON_GetObjectItemCaseSensitive(node, "progress");
    if (cJSON_IsNumber(prog)) {
        int p = prog->valueint;
        if (p < 0) p = 0;
        if (p > 100) p = 100;
        out.progress = static_cast<uint8_t>(p);
    }
    out.color = parse_hex_color(value(node, "color"), default_color);
    out.import_color = parse_hex_color(value(node, "import_color"), 0xA855F7);
    out.export_color = parse_hex_color(value(node, "export_color"), 0x22C55E);
    out.exporting = flag(node, "exporting");
    out.enabled = flag(node, "enabled");
    const cJSON *ti = cJSON_GetObjectItemCaseSensitive(node, "today_import_kwh");
    if (cJSON_IsNumber(ti)) {
        out.has_today_import = true;
        out.today_import_kwh = static_cast<float>(ti->valuedouble);
    }
    const cJSON *te = cJSON_GetObjectItemCaseSensitive(node, "today_export_kwh");
    if (cJSON_IsNumber(te)) {
        out.has_today_export = true;
        out.today_export_kwh = static_cast<float>(te->valuedouble);
    }
    return true;
}

/** Decode one entity, including optional light capabilities and state attributes. */
bool entity(const cJSON *node, PanelEntity &out) {
    if (!cJSON_IsObject(node)) return false;
    const char *id = value(node, "id");
    if (!id || !*id || std::strlen(id) >= sizeof(out.id)) return false;
    out = {};
    out.brightness = -1;
    text(out.id, id);
    text(out.name, value(node, "name"));
    if (!out.name[0]) text(out.name, id);
    text(out.state, value(node, "state"));
    text(out.unit, value(node, "unit"));
    text(out.scope, value(node, "scope"));
    text(out.art, value(node, "art"));
    text(out.title, value(node, "title"));
    text(out.artist, value(node, "artist"));

    if (flag(node, "can_dim")) out.light_caps |= LIGHT_CAP_DIM;
    if (flag(node, "can_ct")) out.light_caps |= LIGHT_CAP_CT;
    if (flag(node, "can_color")) out.light_caps |= LIGHT_CAP_COLOR;
    out.color_active = flag(node, "color_active");

    const cJSON *bri = cJSON_GetObjectItemCaseSensitive(node, "brightness");
    if (cJSON_IsNumber(bri) && bri->valueint >= 0 && bri->valueint <= 100) {
        out.brightness = static_cast<int8_t>(bri->valueint);
    }
    const cJSON *k = cJSON_GetObjectItemCaseSensitive(node, "kelvin");
    if (cJSON_IsNumber(k) && k->valueint > 0 && k->valueint <= 20000) {
        out.kelvin = static_cast<uint16_t>(k->valueint);
    }
    const cJSON *min_k = cJSON_GetObjectItemCaseSensitive(node, "min_kelvin");
    const cJSON *max_k = cJSON_GetObjectItemCaseSensitive(node, "max_kelvin");
    if (cJSON_IsNumber(min_k) && cJSON_IsNumber(max_k) &&
        min_k->valueint >= 1000 && max_k->valueint > min_k->valueint && max_k->valueint <= 20000) {
        out.min_kelvin = static_cast<uint16_t>(min_k->valueint);
        out.max_kelvin = static_cast<uint16_t>(max_k->valueint);
    }
    const cJSON *rgb = cJSON_GetObjectItemCaseSensitive(node, "rgb");
    if (cJSON_IsArray(rgb) && cJSON_GetArraySize(rgb) == 3) {
        const cJSON *r = cJSON_GetArrayItem(rgb, 0);
        const cJSON *g = cJSON_GetArrayItem(rgb, 1);
        const cJSON *b = cJSON_GetArrayItem(rgb, 2);
        if (cJSON_IsNumber(r) && cJSON_IsNumber(g) && cJSON_IsNumber(b)) {
            out.rgb[0] = static_cast<uint8_t>(r->valueint & 0xFF);
            out.rgb[1] = static_cast<uint8_t>(g->valueint & 0xFF);
            out.rgb[2] = static_cast<uint8_t>(b->valueint & 0xFF);
            out.has_rgb = true;
        }
    }
    return true;
}
} // namespace

bool panel_normalize_origin(const char *url, char *out, size_t capacity) {
    if (!url || !out || capacity == 0) return false;
    while (*url == ' ' || *url == '\t') ++url;

    const char *scheme = nullptr;
    size_t scheme_len = 0;
    if (std::strncmp(url, "https://", 8) == 0) {
        scheme = "https://";
        scheme_len = 8;
    } else if (std::strncmp(url, "http://", 7) == 0) {
        scheme = "http://";
        scheme_len = 7;
    } else {
        return false;
    }

    const char *p = url + scheme_len;
    if (!alnum(static_cast<unsigned char>(*p))) return false;
    while (alnum(static_cast<unsigned char>(*p)) || *p == '-' || *p == '.') ++p;
    if (!alnum(static_cast<unsigned char>(p[-1]))) return false;

    if (*p == ':') {
        unsigned port = 0;
        ++p;
        if (*p < '0' || *p > '9') return false;
        while (*p >= '0' && *p <= '9' && port <= 65535) {
            port = port * 10 + static_cast<unsigned>(*p++ - '0');
        }
        if (port == 0 || port > 65535) return false;
    }

    const size_t length = static_cast<size_t>(p - url);
    if (*p == '/') ++p;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p != '\0' || length >= capacity || !scheme) return false;

    std::memcpy(out, url, length);
    out[length] = '\0';
    return true;
}

bool panel_normalize_pairing_code(const char *code, char *out, size_t capacity) {
    if (!code || !out || capacity < 9) return false;
    size_t len = 0;
    for (const char *p = code; *p; ++p) {
        if (*p == '-' || *p == ' ' || *p == '\t') continue;
        const char up = ascii_upper(*p);
        if (!pairing_char(up) || len >= 8) return false;
        out[len++] = up;
    }
    if (len != 8) return false;
    out[len] = '\0';
    return true;
}

bool panel_valid_secret(const char *text_in, size_t minimum, size_t maximum) {
    if (!text_in) return false;
    const size_t length = strnlen(text_in, maximum + 1);
    if (length < minimum || length > maximum) return false;
    for (size_t i = 0; i < length; ++i) {
        const auto c = static_cast<unsigned char>(text_in[i]);
        if (!alnum(c) && text_in[i] != '-' && text_in[i] != '_') return false;
    }
    return true;
}

bool panel_parse_profiles(const char *body, char *session, size_t capacity, PanelSnapshot &out) {
    const Json root = parse(body);
    if (!root || !session || capacity < 17) return false;
    const char *temporary_key = value(root.get(), "session");
    const cJSON *profiles = cJSON_GetObjectItemCaseSensitive(root.get(), "profiles");
    if (!panel_valid_secret(temporary_key, 16, capacity - 1) || !cJSON_IsArray(profiles)) return false;

    out.profile_count = 0;
    const cJSON *node = nullptr;
    cJSON_ArrayForEach(node, profiles) {
        if (out.profile_count == sizeof(out.profiles) / sizeof(*out.profiles)) break;
        auto &profile = out.profiles[out.profile_count];
        const char *id = value(node, "id");
        if (!panel_valid_secret(id, 1, sizeof(profile.id) - 1)) continue;
        text(profile.id, id);
        text(profile.name, value(node, "name"));
        text(profile.area, value(node, "area"));
        ++out.profile_count;
    }
    std::strcpy(session, temporary_key);
    return true;
}

bool panel_parse_token(const char *body, char *token, size_t capacity) {
    const Json root = parse(body);
    if (!root || !token || capacity < 23) return false;
    const char *secret = value(root.get(), "token");
    if (!panel_valid_secret(secret, 22, capacity - 1)) return false;
    std::strcpy(token, secret);
    return true;
}

bool panel_parse_dashboard(const char *body, PanelSnapshot &out) {
    const Json root = parse(body);
    if (!root) return false;
    const char *name = value(root.get(), "name");
    const char *area = value(root.get(), "area");
    if (!name || !area) return false;

    text(out.display_name, name);
    text(out.area, area);

    // Optional synced display settings (rotation, brightness, idle timeout) from HA Sidebar.
    out.has_remote_display = false;
    out.remote_rotation_degrees = 0;
    out.brightness_pct = 100;
    out.idle_timeout_s = 60;
    const cJSON *disp = cJSON_GetObjectItemCaseSensitive(root.get(), "display");
    if (cJSON_IsObject(disp)) {
        out.has_remote_display = true;
        const cJSON *rot = cJSON_GetObjectItemCaseSensitive(disp, "rotation");
        if (cJSON_IsNumber(rot)) {
            const int deg = rot->valueint;
            if (deg == 0 || deg == 90 || deg == 180 || deg == 270) {
                out.remote_rotation_degrees = deg;
            }
        }
        const cJSON *bri = cJSON_GetObjectItemCaseSensitive(disp, "brightness");
        if (cJSON_IsNumber(bri)) {
            int b = bri->valueint;
            if (b < 10) b = 10;
            if (b > 100) b = 100;
            out.brightness_pct = static_cast<uint8_t>(b);
        }
        const cJSON *idle = cJSON_GetObjectItemCaseSensitive(disp, "idle_timeout_s");
        if (cJSON_IsNumber(idle)) {
            int s = idle->valueint;
            if (s < 15) s = 15;
            if (s > 600) s = 600;
            out.idle_timeout_s = static_cast<uint16_t>(s);
        }
        const char *tz = value(disp, "timezone");
        if (tz && tz[0]) text(out.timezone, tz);
    }

    const cJSON *media = cJSON_GetObjectItemCaseSensitive(root.get(), "media_player");
    auto parse_player = [](const cJSON *node, PanelMediaPlayer &mp) -> bool {
        mp = {};
        mp.volume = -1;
        if (!entity(node, mp.base)) return false;
        text(mp.title, value(node, "title"));
        text(mp.artist, value(node, "artist"));
        text(mp.art, value(node, "art"));
        const cJSON *vol = cJSON_GetObjectItemCaseSensitive(node, "volume");
        if (cJSON_IsNumber(vol) && vol->valueint >= 0 && vol->valueint <= 100) {
            mp.volume = static_cast<int8_t>(vol->valueint);
        }
        mp.muted = flag(node, "muted");
        mp.is_default = flag(node, "is_default");
        mp.spotify_capable = flag(node, "spotify_capable");
        return true;
    };
    out.has_media_player = parse_player(media, out.media_player);

    out.has_active_media = false;
    out.active_media = {};
    out.active_media.volume = -1;
    out.media_player_count = 0;
    out.spotify_ready = false;
    out.spotify_message[0] = '\0';
    const cJSON *media_obj = cJSON_GetObjectItemCaseSensitive(root.get(), "media");
    if (cJSON_IsObject(media_obj)) {
        out.spotify_ready = flag(media_obj, "spotify_ready");
        text(out.spotify_message, value(media_obj, "spotify_message"));
        const cJSON *act = cJSON_GetObjectItemCaseSensitive(media_obj, "active_player");
        out.has_active_media = parse_player(act, out.active_media);
        const cJSON *plist = cJSON_GetObjectItemCaseSensitive(media_obj, "players");
        if (cJSON_IsArray(plist)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, plist) {
                if (out.media_player_count == 16) break;
                if (parse_player(node, out.media_players[out.media_player_count])) {
                    ++out.media_player_count;
                }
            }
        }
    }

    out.entity_count = 0;
    constexpr struct {
        const char *key;
        PanelGroup group;
        bool required;
    } groups[] = {
        {"widgets", PanelGroup::Widget, true},
        {"scenes", PanelGroup::Scene, false},
        {"lights", PanelGroup::Light, true},
        {"switches", PanelGroup::Switch, true},
        {"energy_sensors", PanelGroup::Energy, false},
        {"room_media", PanelGroup::Media, false},
        {"outlets", PanelGroup::Outlet, false},
        {"sensors", PanelGroup::Sensor, false},
        {"devices", PanelGroup::Device, true},
    };
    for (const auto &group : groups) {
        const cJSON *list = cJSON_GetObjectItemCaseSensitive(root.get(), group.key);
        if (!cJSON_IsArray(list)) {
            if (group.required) return false;
            continue;
        }
        const cJSON *node = nullptr;
        cJSON_ArrayForEach(node, list) {
            if (out.entity_count == sizeof(out.entities) / sizeof(*out.entities)) break;
            if (entity(node, out.entities[out.entity_count])) {
                out.groups[out.entity_count++] = group.group;
            }
        }
    }

    // Optional Energy section (HomeWizard hero/solar/rings/bars + legacy circles/stats, flow, devices).
    out.energy = {};
    std::strcpy(out.energy.layout, "hw_left");
    const cJSON *energy = cJSON_GetObjectItemCaseSensitive(root.get(), "energy");
    if (cJSON_IsObject(energy)) {
        const char *layout = value(energy, "layout");
        if (layout && layout[0]) text(out.energy.layout, layout);

        const cJSON *hero = cJSON_GetObjectItemCaseSensitive(energy, "hero");
        if (parse_energy_gauge(hero, out.energy.hero, 0xA855F7)) {
            out.energy.has_hero = true;
        }
        const cJSON *solar = cJSON_GetObjectItemCaseSensitive(energy, "solar_ring");
        parse_energy_gauge(solar, out.energy.solar_ring, 0xF59E0B);

        constexpr uint32_t ring_defaults[5] = {0x38BDF8, 0xF43F5E, 0x34D399, 0xF59E0B, 0xFB923C};
        const cJSON *rings = cJSON_GetObjectItemCaseSensitive(energy, "rings");
        if (cJSON_IsArray(rings)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, rings) {
                if (out.energy.ring_count == 5) break;
                const size_t idx = out.energy.ring_count;
                if (parse_energy_gauge(node, out.energy.rings[idx], ring_defaults[idx])) {
                    ++out.energy.ring_count;
                }
            }
        }

        constexpr uint32_t bar_defaults[3] = {0xE2E8F0, 0x22C55E, 0xFB923C};
        const cJSON *bars = cJSON_GetObjectItemCaseSensitive(energy, "bars");
        if (cJSON_IsArray(bars)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, bars) {
                if (out.energy.bar_count == 3) break;
                const size_t idx = out.energy.bar_count;
                if (parse_energy_gauge(node, out.energy.bars[idx], bar_defaults[idx])) {
                    ++out.energy.bar_count;
                }
            }
        }

        const cJSON *circles = cJSON_GetObjectItemCaseSensitive(energy, "circles");
        if (cJSON_IsArray(circles)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, circles) {
                if (out.energy.circle_count == 6) break;
                if (entity(node, out.energy.circles[out.energy.circle_count])) {
                    ++out.energy.circle_count;
                }
            }
        }

        const cJSON *stats = cJSON_GetObjectItemCaseSensitive(energy, "stats");
        if (cJSON_IsArray(stats)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, stats) {
                if (out.energy.stat_count == 4) break;
                if (entity(node, out.energy.stats[out.energy.stat_count])) {
                    ++out.energy.stat_count;
                }
            }
        }

        const cJSON *devices = cJSON_GetObjectItemCaseSensitive(energy, "devices");
        if (cJSON_IsArray(devices)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, devices) {
                if (out.energy.device_count == 20) break;
                const size_t idx = out.energy.device_count;
                if (entity(node, out.energy.devices[idx])) {
                    out.energy.device_favorite[idx] = flag(node, "favorite");
                    ++out.energy.device_count;
                }
            }
        }

        const cJSON *flow = cJSON_GetObjectItemCaseSensitive(energy, "flow");
        std::strcpy(out.energy.flow.period, "day");
        if (cJSON_IsObject(flow)) {
            const char *per = value(flow, "period");
            if (per && per[0]) text(out.energy.flow.period, per);
            auto read_num = [&](const char *key, bool &has_out, float &val_out) {
                const cJSON *item = cJSON_GetObjectItemCaseSensitive(flow, key);
                if (cJSON_IsNumber(item)) {
                    has_out = true;
                    val_out = static_cast<float>(item->valuedouble);
                }
            };
            read_num("grid_w", out.energy.flow.has_grid_w, out.energy.flow.grid_w);
            read_num("solar_w", out.energy.flow.has_solar_w, out.energy.flow.solar_w);
            read_num("home_w", out.energy.flow.has_home_w, out.energy.flow.home_w);
            read_num("grid_kwh", out.energy.flow.has_grid_kwh, out.energy.flow.grid_kwh);
            read_num("solar_kwh", out.energy.flow.has_solar_kwh, out.energy.flow.solar_kwh);
            read_num("return_kwh", out.energy.flow.has_return_kwh, out.energy.flow.return_kwh);
            read_num("solar_to_home_kwh", out.energy.flow.has_solar_to_home_kwh, out.energy.flow.solar_to_home_kwh);
            read_num("solar_to_grid_kwh", out.energy.flow.has_solar_to_grid_kwh, out.energy.flow.solar_to_grid_kwh);
            read_num("home_kwh", out.energy.flow.has_home_kwh, out.energy.flow.home_kwh);
            read_num("low_carbon_kwh", out.energy.flow.has_low_carbon_kwh, out.energy.flow.low_carbon_kwh);
            read_num("cost_eur", out.energy.flow.has_cost_eur, out.energy.flow.cost_eur);
            read_num("gas_m3", out.energy.flow.has_gas_m3, out.energy.flow.gas_m3);
            read_num("water_m3", out.energy.flow.has_water_m3, out.energy.flow.water_m3);
        }
    }

    // Optional Ambient context (local clock/date, timezone, weather, agenda).
    out.ambient = {};
    const cJSON *amb = cJSON_GetObjectItemCaseSensitive(root.get(), "ambient");
    if (cJSON_IsObject(amb)) {
        text(out.ambient.time, value(amb, "time"));
        text(out.ambient.date, value(amb, "date"));
        text(out.ambient.timezone, value(amb, "timezone"));
        const cJSON *w = cJSON_GetObjectItemCaseSensitive(amb, "weather");
        if (cJSON_IsObject(w)) {
            out.ambient.has_weather = true;
            text(out.ambient.weather_cond, value(w, "condition_nl"));
            const cJSON *t = cJSON_GetObjectItemCaseSensitive(w, "temp");
            if (cJSON_IsNumber(t)) {
                const char *u = value(w, "unit");
                std::snprintf(out.ambient.weather_temp, sizeof(out.ambient.weather_temp), "%.1f %s",
                              t->valuedouble, (u && u[0]) ? u : "°C");
            }
            const cJSON *hi = cJSON_GetObjectItemCaseSensitive(w, "high");
            const cJSON *lo = cJSON_GetObjectItemCaseSensitive(w, "low");
            if (cJSON_IsNumber(hi) && cJSON_IsNumber(lo)) {
                std::snprintf(out.ambient.weather_range, sizeof(out.ambient.weather_range), "%.0f° / %.0f°",
                              hi->valuedouble, lo->valuedouble);
            }
        }
        const cJSON *ag = cJSON_GetObjectItemCaseSensitive(amb, "agenda");
        if (cJSON_IsArray(ag)) {
            const cJSON *ev = nullptr;
            cJSON_ArrayForEach(ev, ag) {
                if (out.ambient.agenda_count == 5) break;
                if (!cJSON_IsObject(ev)) continue;
                PanelAgendaItem &item = out.ambient.agenda[out.ambient.agenda_count++];
                item = {};
                text(item.summary, value(ev, "summary"));
                text(item.start, value(ev, "start"));
                text(item.calendar, value(ev, "calendar"));
                item.all_day = flag(ev, "all_day");
            }
        }
    }

    // Optional OTA availability summary + active OTA directive from Home Assistant.
    out.ota_latest_version[0] = '\0';
    out.ota_update_available = false;
    const cJSON *ota_avail = cJSON_GetObjectItemCaseSensitive(root.get(), "ota_available");
    if (cJSON_IsObject(ota_avail)) {
        text(out.ota_latest_version, value(ota_avail, "latest"));
        out.ota_update_available = flag(ota_avail, "has_update");
    }

    out.ota = {};
    const cJSON *ota = cJSON_GetObjectItemCaseSensitive(root.get(), "ota");
    if (cJSON_IsObject(ota)) {
        const char *ver = value(ota, "version");
        const char *sha = value(ota, "sha256");
        const char *url = value(ota, "url");
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(ota, "size");
        if (ver && ver[0] && sha && std::strlen(sha) == 64 && url && url[0] == '/') {
            out.ota.pending = true;
            text(out.ota.version, ver);
            text(out.ota.sha256, sha);
            text(out.ota.url, url);
            out.ota.size = (cJSON_IsNumber(sz) && sz->valuedouble > 0) ? static_cast<size_t>(sz->valuedouble) : 0;
        }
    }
    out.capture_screenshot = flag(root.get(), "capture_screenshot");
    out.upload_logs = flag(root.get(), "upload_logs");
    return true;
}

bool panel_parse_media_catalog(const char *body, PanelSnapshot &out) {
    const Json root = parse(body);
    if (!root) return false;
    text(out.media_catalog_source, value(root.get(), "source"));
    text(out.media_catalog_filter, value(root.get(), "filter"));
    text(out.media_catalog_country, value(root.get(), "country"));
    if (!out.media_catalog_country[0]) std::strcpy(out.media_catalog_country, "NL");
    text(out.media_catalog_query, value(root.get(), "query"));
    const cJSON *pg = cJSON_GetObjectItemCaseSensitive(root.get(), "page");
    const cJSON *tp = cJSON_GetObjectItemCaseSensitive(root.get(), "total_pages");
    const cJSON *ti = cJSON_GetObjectItemCaseSensitive(root.get(), "total_items");
    out.media_catalog_page = (cJSON_IsNumber(pg) && pg->valueint >= 1) ? static_cast<uint16_t>(pg->valueint) : 1;
    out.media_catalog_total_pages = (cJSON_IsNumber(tp) && tp->valueint >= 1) ? static_cast<uint16_t>(tp->valueint) : 1;
    out.media_catalog_total_items = (cJSON_IsNumber(ti) && ti->valueint >= 0) ? static_cast<uint16_t>(ti->valueint) : 0;
    out.media_catalog_ready = flag(root.get(), "ready");
    text(out.media_catalog_message, value(root.get(), "message"));
    out.media_catalog_count = 0;
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root.get(), "items");
    if (cJSON_IsArray(items)) {
        const cJSON *node = nullptr;
        cJSON_ArrayForEach(node, items) {
            if (out.media_catalog_count == 24) break;
            if (!cJSON_IsObject(node)) continue;
            const char *id = value(node, "id");
            const char *name = value(node, "name");
            if (!id || !*id) continue;
            PanelMediaItem &it = out.media_catalog[out.media_catalog_count++];
            it = {};
            text(it.id, id);
            text(it.name, name && *name ? name : id);
            text(it.type, value(node, "type"));
            text(it.art, value(node, "art"));
            it.favorite = flag(node, "favorite");
        }
    }
    return true;
}

bool panel_parse_floors_rooms(const char *body, PanelSnapshot &out) {
    const Json root = parse(body);
    if (!root) return false;
    const cJSON *floors = cJSON_GetObjectItemCaseSensitive(root.get(), "floors");
    if (!cJSON_IsArray(floors)) return false;

    out.floor_count = 0;
    const cJSON *fnode = nullptr;
    cJSON_ArrayForEach(fnode, floors) {
        if (out.floor_count == 8) break;
        if (!cJSON_IsObject(fnode)) continue;
        const char *fid = value(fnode, "id");
        const char *fname = value(fnode, "name");
        if (!fid || !*fid) continue;
        PanelFloorSummary &fl = out.floors[out.floor_count++];
        fl = {};
        text(fl.id, fid);
        text(fl.name, fname && *fname ? fname : fid);
        const cJSON *lvl = cJSON_GetObjectItemCaseSensitive(fnode, "level");
        fl.level = cJSON_IsNumber(lvl) ? static_cast<int8_t>(lvl->valueint) : 0;
        const cJSON *lon = cJSON_GetObjectItemCaseSensitive(fnode, "lights_on");
        fl.lights_on = (cJSON_IsNumber(lon) && lon->valueint > 0) ? static_cast<uint8_t>(lon->valueint) : 0;
        const cJSON *rooms = cJSON_GetObjectItemCaseSensitive(fnode, "rooms");
        if (cJSON_IsArray(rooms)) {
            const cJSON *rnode = nullptr;
            cJSON_ArrayForEach(rnode, rooms) {
                if (fl.room_count == 12) break;
                if (!cJSON_IsObject(rnode)) continue;
                const char *rid = value(rnode, "id");
                const char *rname = value(rnode, "name");
                if (!rid || !*rid) continue;
                PanelRoomSummary &rm = fl.rooms[fl.room_count++];
                rm = {};
                text(rm.id, rid);
                text(rm.name, rname && *rname ? rname : rid);
                const cJSON *rlon = cJSON_GetObjectItemCaseSensitive(rnode, "lights_on");
                const cJSON *rltot = cJSON_GetObjectItemCaseSensitive(rnode, "lights_total");
                rm.lights_on = (cJSON_IsNumber(rlon) && rlon->valueint > 0) ? static_cast<uint8_t>(rlon->valueint) : 0;
                rm.lights_total = (cJSON_IsNumber(rltot) && rltot->valueint > 0) ? static_cast<uint8_t>(rltot->valueint) : 0;
                text(rm.temp, value(rnode, "temp"));
                text(rm.humidity, value(rnode, "humidity"));
            }
        }
    }
    return true;
}

bool panel_parse_room_detail(const char *body, PanelRoomView &out) {
    const Json root = parse(body);
    if (!root) return false;
    const char *aid = value(root.get(), "area_id");
    const char *aname = value(root.get(), "area");
    if (!aid || !*aid || !aname) return false;

    out = {};
    out.loaded = true;
    out.loading = false;
    text(out.area_id, aid);
    text(out.area_name, aname);

    const cJSON *media = cJSON_GetObjectItemCaseSensitive(root.get(), "media_player");
    if (cJSON_IsObject(media)) {
        PanelMediaPlayer &mp = out.media_player;
        mp = {};
        mp.volume = -1;
        if (entity(media, mp.base)) {
            text(mp.title, value(media, "title"));
            text(mp.artist, value(media, "artist"));
            text(mp.art, value(media, "art"));
            const cJSON *vol = cJSON_GetObjectItemCaseSensitive(media, "volume");
            if (cJSON_IsNumber(vol) && vol->valueint >= 0 && vol->valueint <= 100) {
                mp.volume = static_cast<int8_t>(vol->valueint);
            }
            mp.muted = flag(media, "muted");
            mp.is_default = flag(media, "is_default");
            mp.spotify_capable = flag(media, "spotify_capable");
            out.has_media_player = true;
        }
    }

    constexpr struct {
        const char *key;
        PanelGroup group;
    } groups[] = {
        {"widgets", PanelGroup::Widget},
        {"scenes", PanelGroup::Scene},
        {"lights", PanelGroup::Light},
        {"switches", PanelGroup::Switch},
        {"energy_sensors", PanelGroup::Energy},
        {"room_media", PanelGroup::Media},
        {"outlets", PanelGroup::Outlet},
        {"sensors", PanelGroup::Sensor},
        {"devices", PanelGroup::Device},
    };
    for (const auto &g : groups) {
        const cJSON *list = cJSON_GetObjectItemCaseSensitive(root.get(), g.key);
        if (!cJSON_IsArray(list)) continue;
        const cJSON *node = nullptr;
        cJSON_ArrayForEach(node, list) {
            if (out.entity_count == 48) break;
            if (entity(node, out.entities[out.entity_count])) {
                out.groups[out.entity_count++] = g.group;
            }
        }
    }
    return true;
}

bool panel_parse_security(const char *body, PanelSecurityState &out) {
    const Json root = parse(body);
    if (!root) return false;
    out = {};
    out.loaded = true;
    out.loading = false;

    const cJSON *oc = cJSON_GetObjectItemCaseSensitive(root.get(), "open_count");
    out.open_count = (cJSON_IsNumber(oc) && oc->valueint > 0) ? static_cast<uint8_t>(oc->valueint) : 0;
    const cJSON *uc = cJSON_GetObjectItemCaseSensitive(root.get(), "user_count");
    out.user_count = (cJSON_IsNumber(uc) && uc->valueint > 0) ? static_cast<uint8_t>(uc->valueint) : 0;
    const char *lu = value(root.get(), "last_user");
    if (lu && lu[0]) {
        std::snprintf(out.feedback, sizeof(out.feedback), "Uitgevoerd door %s", lu);
    }

    const cJSON *panels = cJSON_GetObjectItemCaseSensitive(root.get(), "panels");
    if (cJSON_IsArray(panels)) {
        const cJSON *node = nullptr;
        cJSON_ArrayForEach(node, panels) {
            if (out.panel_count == 6) break;
            if (!cJSON_IsObject(node)) continue;
            const char *id = value(node, "id");
            if (!id || !*id) continue;
            PanelAlarmInfo &p = out.panels[out.panel_count++];
            p = {};
            text(p.id, id);
            text(p.name, value(node, "name"));
            text(p.state, value(node, "state"));
            const cJSON *modes = cJSON_GetObjectItemCaseSensitive(node, "modes");
            if (cJSON_IsArray(modes)) {
                const cJSON *m = nullptr;
                cJSON_ArrayForEach(m, modes) {
                    const char *ms = cJSON_GetStringValue(m);
                    if (!ms) continue;
                    if (std::strcmp(ms, "armed_home") == 0) p.mode_mask |= 1u;
                    else if (std::strcmp(ms, "armed_away") == 0) p.mode_mask |= 2u;
                    else if (std::strcmp(ms, "armed_night") == 0) p.mode_mask |= 4u;
                    else if (std::strcmp(ms, "armed_vacation") == 0) p.mode_mask |= 8u;
                }
            }
            if (!p.mode_mask) p.mode_mask = 7u;
        }
    }

    const cJSON *sensors = cJSON_GetObjectItemCaseSensitive(root.get(), "sensors");
    if (cJSON_IsArray(sensors)) {
        const cJSON *node = nullptr;
        cJSON_ArrayForEach(node, sensors) {
            if (out.sensor_count == 16) break;
            if (!cJSON_IsObject(node)) continue;
            const char *id = value(node, "id");
            if (!id || !*id) continue;
            PanelSecuritySensor &s = out.sensors[out.sensor_count++];
            s = {};
            text(s.id, id);
            text(s.name, value(node, "name"));
            text(s.device_class, value(node, "device_class"));
            s.open = flag(node, "open");
        }
    }
    return true;
}

bool panel_parse_cameras(const char *body, PanelSnapshot &out) {
    const Json root = parse(body);
    if (!root) return false;
    const cJSON *cams = cJSON_GetObjectItemCaseSensitive(root.get(), "cameras");
    if (!cJSON_IsArray(cams)) return false;
    out.camera_count = 0;
    const cJSON *node = nullptr;
    cJSON_ArrayForEach(node, cams) {
        if (out.camera_count == 8) break;
        if (!cJSON_IsObject(node)) continue;
        const char *id = value(node, "id");
        if (!id || !*id) continue;
        PanelCameraInfo &c = out.cameras[out.camera_count++];
        c = {};
        text(c.id, id);
        text(c.name, value(node, "name"));
        text(c.state, value(node, "state"));
        const cJSON *views = cJSON_GetObjectItemCaseSensitive(node, "views");
        if (cJSON_IsArray(views)) {
            const cJSON *vn = nullptr;
            cJSON_ArrayForEach(vn, views) {
                if (c.view_count == 3) break;
                if (!cJSON_IsObject(vn)) continue;
                const char *vid = value(vn, "id");
                if (!vid || !*vid) continue;
                PanelCameraView &vw = c.views[c.view_count++];
                vw = {};
                text(vw.id, vid);
                text(vw.label, value(vn, "label"));
                vw.live = flag(vn, "live");
            }
        }
        if (c.view_count == 0) {
            // Fallback for older HA integration returning flat camera entries.
            PanelCameraView &vw = c.views[c.view_count++];
            vw = {};
            text(vw.id, c.id);
            text(vw.label, "Bekijken");
            vw.live = true;
        }
    }
    return true;
}
