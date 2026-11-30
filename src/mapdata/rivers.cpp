#include "pat/mapdata/rivers.hpp"

#include "pat/core/file_io.hpp"
#include "pat/mapdata/map_migrate.hpp"
#include "pat/mapdata/pmd2_container.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <tuple>
#include <utility>

#include "layer_codec.hpp"

namespace pat::mapdata {

namespace {

using core::Error;
using core::Result;

constexpr std::int32_t kSub = kRiverSubpixel;
/// A line is turned around when its start lies this much lower than its end (40 units = 6 m on an
/// imported map): Natural Earth draws most lines downstream, flat ones are left as they are.
constexpr int kUphillMargin = 40;
/// A free source narrows over this stretch (pixels), at most half of the line [предл.].
constexpr double kSourceTaperPx = 48.0;
/// A line start within this distance (1/16 px) of another line is a continuation, not a source.
constexpr std::int32_t kTouchDistance = 2 * kSub;

Error pgl_error(const std::string& what) {
    return codec::make_error(river_import_error::kBadPolylines, "rivers.pgl: " + what);
}

/// Splits off the next whitespace-separated token of `line`.
std::string_view next_token(std::string_view& line) {
    std::size_t b = 0;
    while (b < line.size() && line[b] == ' ') {
        ++b;
    }
    std::size_t e = b;
    while (e < line.size() && line[e] != ' ') {
        ++e;
    }
    const std::string_view token = line.substr(b, e - b);
    line.remove_prefix(e);
    return token;
}

template <class T>
bool parse_int(std::string_view token, T& out) {
    const char* end = token.data() + token.size();
    const auto r = std::from_chars(token.data(), end, out);
    return !token.empty() && r.ec == std::errc() && r.ptr == end;
}

struct Pt {
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(const Pt&) const = default;
};

double seg_length(Pt a, Pt b) {
    return std::hypot(static_cast<double>(b.x - a.x), static_cast<double>(b.y - a.y));
}

void push_unique(std::vector<Pt>& pts, Pt p) {
    if (pts.empty() || !(pts.back() == p)) {
        pts.push_back(p);
    }
}

std::vector<std::uint8_t> salt_ids(const PhysicalLayer& physical) {
    std::vector<std::uint8_t> salt(physical.water_bodies.size() + 1, 0);
    for (const WaterBody& b : physical.water_bodies) {
        if (b.id < salt.size() && b.kind != WaterKind::lake) {
            salt[b.id] = 1;
        }
    }
    return salt;
}

/// A cut piece of a line, ready to become a river.
struct Piece {
    std::string key;
    bool from_sea = false;  ///< Starts where the line comes out of a sea (never a source).
    std::vector<Pt> pts;
    std::vector<std::uint8_t> cls;  ///< Width class per point, non-decreasing.
};

std::string unique_key(const std::string& base, std::set<std::string>& used) {
    if (used.insert(base).second) {
        return base;
    }
    for (std::size_t n = 2;; ++n) {
        const std::string suffix = "-" + std::to_string(n);
        std::string key = base.substr(0, kMaxRiverKeyLength - suffix.size()) + suffix;
        if (used.insert(key).second) {
            return key;
        }
    }
}

}  // namespace

// ---- PGL1 ----------------------------------------------------------------------------------------

Result<PglFile, Error> parse_pgl(std::string_view text) {
    using R = Result<PglFile, Error>;
    PglFile out;
    std::size_t pos = 0;
    const auto next_line = [&](std::string_view& line) {
        if (pos >= text.size()) {
            return false;
        }
        std::size_t e = text.find('\n', pos);
        if (e == std::string_view::npos) {
            e = text.size();
        }
        line = text.substr(pos, e - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        pos = e + 1;
        return true;
    };

    std::string_view line;
    if (!next_line(line) || next_token(line) != "PGL1") {
        return R::err(pgl_error("not a PGL1 file"));
    }
    out.kind = std::string(next_token(line));
    std::uint32_t subpixel = 0;
    std::size_t count = 0;
    if (!parse_int(next_token(line), out.width) || !parse_int(next_token(line), out.height) ||
        !parse_int(next_token(line), subpixel) || !parse_int(next_token(line), count) ||
        subpixel != static_cast<std::uint32_t>(kSub) || out.width == 0 || out.height == 0) {
        return R::err(pgl_error("bad header"));
    }
    const std::int64_t max_x = static_cast<std::int64_t>(out.width) * kSub;
    const std::int64_t max_y = static_cast<std::int64_t>(out.height) * kSub;
    out.lines.reserve(count);
    for (std::size_t n = 1; n <= count; ++n) {
        std::size_t number = 0;
        unsigned rank = 0;
        std::size_t points = 0;
        if (!next_line(line) || next_token(line) != "L" || !parse_int(next_token(line), number) ||
            !parse_int(next_token(line), rank) || !parse_int(next_token(line), points) || number != n ||
            rank > 255 || points < 2) {
            return R::err(pgl_error("bad line header " + std::to_string(n)));
        }
        PglLine pl;
        pl.rank = static_cast<std::uint8_t>(rank);
        pl.key = std::string(next_token(line));
        if (pl.key != "-" && !codec::valid_ascii_key(pl.key, kMaxRiverKeyLength)) {
            return R::err(pgl_error("bad key of line " + std::to_string(n)));
        }
        pl.xy.reserve(points * 2);
        for (std::size_t k = 0; k < points; ++k) {
            std::int64_t x = 0;
            std::int64_t y = 0;
            if (!next_line(line) || !parse_int(next_token(line), x) || !parse_int(next_token(line), y) ||
                x < 0 || y < 0 || x > max_x || y > max_y) {
                return R::err(pgl_error("bad point in line " + std::to_string(n)));
            }
            pl.xy.push_back(static_cast<std::int32_t>(x));
            pl.xy.push_back(static_cast<std::int32_t>(y));
        }
        out.lines.push_back(std::move(pl));
    }
    return R::ok(std::move(out));
}

Result<PglFile, Error> read_pgl_file(const std::filesystem::path& path) {
    auto bytes = core::read_file_bytes(path);
    if (!bytes) {
        return Result<PglFile, Error>::err(pgl_error("cannot read " + path.string()));
    }
    const std::vector<std::uint8_t>& b = bytes.value();
    return parse_pgl(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
}

std::uint8_t width_class_of_scalerank(std::uint8_t scalerank) noexcept {
    const int c = (12 - std::min<int>(scalerank, 10)) * 3;
    return static_cast<std::uint8_t>(std::clamp(c, 6, 36));
}

// ---- Natural Earth lines -> RIVR/RVEC --------------------------------------------------------------

Result<RiverLayer, Error>
rivers_from_polylines(const PglFile& pgl, const PhysicalLayer& physical, RiverImportReport* report) {
    using R = Result<RiverLayer, Error>;
    if (pgl.width != physical.width || pgl.height != physical.height) {
        return R::err(pgl_error("canvas differs from the map size"));
    }
    RiverImportReport rep;
    rep.lines = pgl.lines.size();
    const std::int32_t lim_x = static_cast<std::int32_t>(physical.width) * kSub - 1;
    const std::int32_t lim_y = static_cast<std::int32_t>(physical.height) * kSub - 1;
    const std::vector<std::uint8_t> salt = salt_ids(physical);
    const auto pixel_of = [&](Pt p) {
        return static_cast<std::size_t>(p.y / kSub) * physical.width + static_cast<std::size_t>(p.x / kSub);
    };
    const auto in_sea = [&](Pt p) {
        const std::uint16_t id = physical.water_body[pixel_of(p)];
        return id != 0 && id < salt.size() && salt[id] != 0;
    };
    // The point between a (inside) and b where the line leaves `inside`, in quarter-pixel steps: the last
    // sample that is still inside.
    const auto last_inside = [&](Pt a, Pt b, bool want_sea) {
        const int steps = std::max(1, static_cast<int>(std::ceil(seg_length(a, b) / (kSub / 4.0))));
        Pt last = a;
        for (int i = 1; i <= steps; ++i) {
            const double t = static_cast<double>(i) / steps;
            const Pt q{static_cast<std::int32_t>(std::lround(a.x + (b.x - a.x) * t)),
                       static_cast<std::int32_t>(std::lround(a.y + (b.y - a.y) * t))};
            if (in_sea(q) != want_sea) {
                break;
            }
            last = q;
        }
        return last;
    };

    // 1. Natural Earth splits a river into pieces drawn in either direction. Pieces of one name that meet
    // end to end (the same point) are joined into a chain, so a river is oriented as a whole and drawn
    // without seams. A meeting of more than two ends (a fork) stops the chain.
    struct Chain {
        std::string key;
        std::vector<Pt> pts;
        std::vector<std::uint8_t> cls;
    };
    std::vector<Chain> chains;
    {
        const std::size_t count = pgl.lines.size();
        const auto end_point = [&](std::size_t end) {
            const std::vector<std::int32_t>& xy = pgl.lines[end / 2].xy;
            const std::size_t o = end % 2 == 0 ? 0 : xy.size() - 2;
            return Pt{xy[o], xy[o + 1]};
        };
        std::map<std::tuple<std::string, std::int32_t, std::int32_t>, std::vector<std::size_t>> nodes;
        for (std::size_t end = 0; end < 2 * count; ++end) {
            if (pgl.lines[end / 2].key != "-") {
                const Pt p = end_point(end);
                nodes[{pgl.lines[end / 2].key, p.x, p.y}].push_back(end);
            }
        }
        // The other end at a joint of exactly two ends, or none.
        const auto partner = [&](std::size_t end) -> std::optional<std::size_t> {
            if (pgl.lines[end / 2].key == "-") {
                return std::nullopt;
            }
            const Pt p = end_point(end);
            const std::vector<std::size_t>& v = nodes.at({pgl.lines[end / 2].key, p.x, p.y});
            if (v.size() != 2) {
                return std::nullopt;
            }
            return v[0] == end ? v[1] : v[0];
        };
        std::vector<std::uint8_t> taken(count, 0);
        const auto walk = [&](std::size_t end) {
            Chain c;
            c.key = pgl.lines[end / 2].key;
            const auto add = [&](Pt p, std::uint8_t cls) {
                p.x = std::min(p.x, lim_x);
                p.y = std::min(p.y, lim_y);
                if (!c.pts.empty() && c.pts.back() == p) {
                    c.cls.back() = std::max(c.cls.back(), cls);
                    return;
                }
                c.pts.push_back(p);
                c.cls.push_back(cls);
            };
            for (;;) {
                const std::size_t i = end / 2;
                if (taken[i] != 0) {
                    break;
                }
                taken[i] = 1;
                const std::vector<std::int32_t>& xy = pgl.lines[i].xy;
                const std::uint8_t cls = width_class_of_scalerank(pgl.lines[i].rank);
                const std::size_t n = xy.size() / 2;
                for (std::size_t k = 0; k < n; ++k) {
                    const std::size_t j = end % 2 == 0 ? k : n - 1 - k;
                    add(Pt{xy[2 * j], xy[2 * j + 1]}, cls);
                }
                const auto next = partner(end % 2 == 0 ? end + 1 : end - 1);
                if (!next) {
                    break;
                }
                end = *next;
            }
            chains.push_back(std::move(c));
        };
        // Chains start at ends that are not joints; whatever is left lies on loops.
        for (std::size_t end = 0; end < 2 * count; ++end) {
            if (taken[end / 2] == 0 && !partner(end)) {
                walk(end);
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (taken[i] == 0) {
                walk(2 * i);
            }
        }
    }
    rep.chains = chains.size();

    // 2. Orient each chain downstream by the DEM, make the width classes non-decreasing, cut at the sea.
    std::vector<Piece> pieces;
    for (Chain& chain : chains) {
        if (chain.pts.size() < 2) {
            ++rep.dropped;
            continue;
        }
        if (static_cast<int>(physical.heights[pixel_of(chain.pts.front())]) + kUphillMargin <
            static_cast<int>(physical.heights[pixel_of(chain.pts.back())])) {
            std::reverse(chain.pts.begin(), chain.pts.end());
            std::reverse(chain.cls.begin(), chain.cls.end());
            ++rep.reversed;
        }
        for (std::size_t k = 1; k < chain.cls.size(); ++k) {
            chain.cls[k] = std::max(chain.cls[k], chain.cls[k - 1]);
        }
        const std::vector<Pt>& pts = chain.pts;
        Piece cur{chain.key, false, {}, {}};
        const auto add = [&](Pt p, std::uint8_t cls) {
            if (!cur.pts.empty() && cur.pts.back() == p) {
                return;
            }
            cur.pts.push_back(p);
            cur.cls.push_back(cls);
        };
        for (std::size_t k = 0; k < pts.size(); ++k) {
            const Pt p = pts[k];
            if (!in_sea(p)) {
                if (cur.pts.empty() && k > 0) {
                    // Coming out of the sea: start at the first land sample (walk back from p).
                    cur.from_sea = true;
                    add(last_inside(p, pts[k - 1], false), chain.cls[k]);
                }
                add(p, chain.cls[k]);
                continue;
            }
            if (!cur.pts.empty()) {
                add(last_inside(cur.pts.back(), p, false), cur.cls.back());
                if (cur.pts.size() >= 2) {
                    pieces.push_back(std::move(cur));
                } else {
                    ++rep.dropped;
                }
                cur = Piece{chain.key, false, {}, {}};
            }
        }
        if (cur.pts.size() >= 2) {
            pieces.push_back(std::move(cur));
        } else if (!cur.pts.empty()) {
            ++rep.dropped;
        }
    }
    if (pieces.size() > 65535U) {
        return R::err(pgl_error("too many river pieces"));
    }

    // 3. Free sources: the first point of a piece far from every point of the other pieces.
    struct CellPoint {
        std::uint64_t cell = 0;
        std::uint32_t piece = 0;
        Pt p;
    };
    constexpr std::int32_t kCell = 4 * kSub;
    const auto cell_key = [](std::int32_t cx, std::int32_t cy) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cy)) << 32U) |
               static_cast<std::uint32_t>(cx);
    };
    std::vector<CellPoint> grid;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        for (const Pt& p : pieces[i].pts) {
            grid.push_back({cell_key(p.x / kCell, p.y / kCell), static_cast<std::uint32_t>(i), p});
        }
    }
    std::sort(grid.begin(), grid.end(), [](const CellPoint& a, const CellPoint& b) {
        return a.cell != b.cell ? a.cell < b.cell : a.piece < b.piece;
    });
    const auto touches_other = [&](std::size_t piece, Pt p) {
        for (std::int32_t dy = -1; dy <= 1; ++dy) {
            for (std::int32_t dx = -1; dx <= 1; ++dx) {
                const std::int32_t cx = p.x / kCell + dx;
                const std::int32_t cy = p.y / kCell + dy;
                if (cx < 0 || cy < 0) {
                    continue;
                }
                const std::uint64_t key = cell_key(cx, cy);
                auto it =
                    std::lower_bound(grid.begin(), grid.end(), key, [](const CellPoint& c, std::uint64_t k) {
                        return c.cell < k;
                    });
                for (; it != grid.end() && it->cell == key; ++it) {
                    if (it->piece != piece && seg_length(it->p, p) <= kTouchDistance) {
                        return true;
                    }
                }
            }
        }
        return false;
    };

    // 4. Rivers: width classes (narrowing at a free source), keys, RIVR.
    RiverLayer layer;
    layer.rank_raster.assign(physical.pixel_count(), 0);
    std::set<std::string> used;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const Piece& piece = pieces[i];
        const bool source = !piece.from_sea && !touches_other(i, piece.pts.front());
        double total = 0.0;
        for (std::size_t k = 1; k < piece.pts.size(); ++k) {
            total += seg_length(piece.pts[k - 1], piece.pts[k]);
        }
        const double taper = std::min(kSourceTaperPx * kSub, 0.5 * total);
        River river;
        river.id = static_cast<std::uint16_t>(layer.rivers.size() + 1);
        river.key = unique_key(piece.key == "-" ? std::string("river") : piece.key, used);
        double along = 0.0;
        for (std::size_t k = 0; k < piece.pts.size(); ++k) {
            if (k > 0) {
                along += seg_length(piece.pts[k - 1], piece.pts[k]);
            }
            std::uint8_t c = piece.cls[k];
            if (source && along < taper) {
                const double t = along / taper;
                const double s = t * t * (3.0 - 2.0 * t);
                c = static_cast<std::uint8_t>(std::max<long>(1, std::lround(c * (1.0 + 2.0 * s) / 3.0)));
            }
            river.points.push_back(RiverPoint{piece.pts[k].x, piece.pts[k].y, c});
        }
        river.rank = river.points.back().width_class;
        rep.sources += source ? 1 : 0;
        rep.points += river.points.size();

        // RIVR: every quarter pixel along the line, the larger class wins, seas stay clear.
        for (std::size_t k = 1; k < piece.pts.size(); ++k) {
            const Pt a = piece.pts[k - 1];
            const Pt b = piece.pts[k];
            const std::uint8_t c = river.points[k].width_class;
            const int steps = std::max(1, static_cast<int>(std::ceil(seg_length(a, b) / (kSub / 4.0))));
            for (int s = 0; s <= steps; ++s) {
                const double t = static_cast<double>(s) / steps;
                const Pt q{static_cast<std::int32_t>(std::lround(a.x + (b.x - a.x) * t)),
                           static_cast<std::int32_t>(std::lround(a.y + (b.y - a.y) * t))};
                if (!in_sea(q)) {
                    std::uint8_t& cell = layer.rank_raster[pixel_of(q)];
                    cell = std::max(cell, c);
                }
            }
        }
        layer.rivers.push_back(std::move(river));
    }
    rep.rivers = layer.rivers.size();
    rep.pixels = static_cast<std::size_t>(std::count_if(
        layer.rank_raster.begin(), layer.rank_raster.end(), [](std::uint8_t v) { return v != 0; }));
    if (auto ok = validate_rivers(layer, physical); !ok) {
        return R::err(ok.error());
    }
    if (report != nullptr) {
        *report = rep;
    }
    return R::ok(std::move(layer));
}

// ---- drainage rivers ------------------------------------------------------------------------------

std::vector<River> trace_rivers(const MapData& map, const RiverTraceParams& params) {
    std::vector<River> out;
    if (map.pixel_count() == 0 || map.heights.size() != map.pixel_count()) {
        return out;
    }
    // Large maps are traced on a coarser grid of cells `step` pixels wide (the centre pixel of a cell stands
    // for it), so the work stays near max_pixels; the smoothing below hides the coarser steps.
    std::uint32_t step = 1;
    while (static_cast<std::uint64_t>(map.width / step) * (map.height / step) > params.max_pixels &&
           map.width / (step * 2) >= 2 && map.height / (step * 2) >= 2) {
        step *= 2;
    }
    const auto w = static_cast<std::int64_t>(map.width / step);
    const auto h = static_cast<std::int64_t>(map.height / step);
    const auto n = static_cast<std::size_t>(w * h);
    std::vector<std::uint8_t> cell_land(n, 0);
    std::vector<std::uint16_t> cell_height(n, 0);
    for (std::int64_t y = 0; y < h; ++y) {
        for (std::int64_t x = 0; x < w; ++x) {
            const std::size_t full = map.index(static_cast<std::uint32_t>(x * step + step / 2),
                                               static_cast<std::uint32_t>(y * step + step / 2));
            const auto i = static_cast<std::size_t>(y * w + x);
            cell_land[i] = map.is_land(full) ? 1 : 0;
            cell_height[i] = map.surface_height(full);
        }
    }
    const std::uint32_t min_area = params.min_area_px != 0
                                       ? params.min_area_px
                                       : std::max<std::uint32_t>(48, static_cast<std::uint32_t>(n / 2500));

    // Priority flood from the coast and the map edge: the pixel that floods a neighbour is its outlet, so
    // the flood tree is a drainage tree on the depression-filled surface. Ties go by pixel index.
    std::vector<std::int32_t> down(n, -1);
    std::vector<std::uint8_t> seen(n, 0);
    std::vector<std::uint32_t> order;
    order.reserve(n);
    using Item = std::uint64_t;  // level << 32 | pixel
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    const auto land = [&](std::int64_t x, std::int64_t y) {
        return cell_land[static_cast<std::size_t>(y * w + x)] != 0;
    };
    for (std::int64_t y = 0; y < h; ++y) {
        for (std::int64_t x = 0; x < w; ++x) {
            if (!land(x, y)) {
                continue;
            }
            const bool edge = x == 0 || y == 0 || x == w - 1 || y == h - 1;
            const bool coast =
                edge || !land(x - 1, y) || !land(x + 1, y) || !land(x, y - 1) || !land(x, y + 1);
            if (coast) {
                const auto i = static_cast<std::size_t>(y * w + x);
                seen[i] = 1;
                open.push((static_cast<Item>(cell_height[i]) << 32U) | i);
            }
        }
    }
    while (!open.empty()) {
        const Item top = open.top();
        open.pop();
        const auto c = static_cast<std::uint32_t>(top & 0xFFFFFFFFU);
        const auto level = static_cast<std::uint16_t>(top >> 32U);
        order.push_back(c);
        const std::int64_t cx = c % w;
        const std::int64_t cy = c / w;
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const std::int64_t x = cx + dx;
                const std::int64_t y = cy + dy;
                if ((dx == 0 && dy == 0) || x < 0 || y < 0 || x >= w || y >= h || !land(x, y)) {
                    continue;
                }
                const auto i = static_cast<std::size_t>(y * w + x);
                if (seen[i] != 0) {
                    continue;
                }
                seen[i] = 1;
                down[i] = static_cast<std::int32_t>(c);
                open.push((static_cast<Item>(std::max(cell_height[i], level)) << 32U) | i);
            }
        }
    }

    // Upstream area, then the main upstream branch of every river pixel.
    std::vector<std::uint32_t> acc(n, 0);
    for (const std::uint32_t c : order) {
        acc[c] = 1;
    }
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        if (down[*it] >= 0) {
            acc[static_cast<std::size_t>(down[*it])] += acc[*it];
        }
    }
    std::vector<std::int32_t> main_up(n, -1);
    for (const std::uint32_t c : order) {
        if (acc[c] < min_area || down[c] < 0) {
            continue;
        }
        std::int32_t& m = main_up[static_cast<std::size_t>(down[c])];
        if (m < 0 || acc[c] > acc[static_cast<std::size_t>(m)] ||
            (acc[c] == acc[static_cast<std::size_t>(m)] && static_cast<std::int32_t>(c) < m)) {
            m = static_cast<std::int32_t>(c);
        }
    }
    const auto class_of = [&](std::uint32_t a) {
        const double c = 3.0 + 3.0 * std::log2(static_cast<double>(a) / min_area);
        return static_cast<std::uint8_t>(std::clamp(static_cast<int>(c), 3, 36));
    };

    // Chains from every source; a chain ends at the water, the map edge or a junction where it is not
    // the main branch.
    struct Raw {
        double x;
        double y;
        std::uint8_t c;
    };
    for (std::size_t s = 0; s < n; ++s) {
        if (acc[s] < min_area || main_up[s] >= 0) {
            continue;
        }
        std::vector<Raw> chain;
        const auto centre = [&](std::size_t i, std::uint8_t c) {
            const auto cx = static_cast<std::uint32_t>(static_cast<std::int64_t>(i) % w);
            const auto cy = static_cast<std::uint32_t>(static_cast<std::int64_t>(i) / w);
            return Raw{static_cast<double>(cx * step + step / 2) * kSub + kSub / 2,
                       static_cast<double>(cy * step + step / 2) * kSub + kSub / 2,
                       c};
        };
        std::size_t cur = s;
        chain.push_back(centre(cur, class_of(acc[cur])));
        for (;;) {
            const std::int32_t d = down[cur];
            if (d < 0) {
                // Mouth: almost half a pixel towards the first water neighbour, still inside the pixel.
                const std::int64_t x = static_cast<std::int64_t>(cur) % w;
                const std::int64_t y = static_cast<std::int64_t>(cur) / w;
                constexpr std::array<std::array<int, 2>, 4> kDirs = {{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
                for (const auto& dir : kDirs) {
                    const std::int64_t nx = x + dir[0];
                    const std::int64_t ny = y + dir[1];
                    if (nx >= 0 && ny >= 0 && nx < w && ny < h && !land(nx, ny)) {
                        Raw m = chain.back();
                        m.x += dir[0] * (static_cast<double>(step) * kSub / 2 - 1);
                        m.y += dir[1] * (static_cast<double>(step) * kSub / 2 - 1);
                        chain.push_back(m);
                        break;
                    }
                }
                break;
            }
            const auto next = static_cast<std::size_t>(d);
            const bool on_main = main_up[next] == static_cast<std::int32_t>(cur);
            // A tributary keeps its own width up to the junction.
            chain.push_back(centre(next, on_main ? class_of(acc[next]) : chain.back().c));
            if (!on_main) {
                break;
            }
            cur = next;
        }
        if (chain.size() < params.min_length_px) {
            continue;
        }
        // Smooth the pixel staircase over five points; the ends stay where they are.
        River river;
        for (std::size_t k = 0; k < chain.size(); ++k) {
            double x = chain[k].x;
            double y = chain[k].y;
            if (k > 0 && k + 1 < chain.size()) {
                const std::size_t a = k >= 2 ? k - 2 : 0;
                const std::size_t b = std::min(k + 2, chain.size() - 1);
                x = 0.0;
                y = 0.0;
                for (std::size_t j = a; j <= b; ++j) {
                    x += chain[j].x;
                    y += chain[j].y;
                }
                x /= static_cast<double>(b - a + 1);
                y /= static_cast<double>(b - a + 1);
            }
            const RiverPoint p{static_cast<std::int32_t>(std::lround(x)),
                               static_cast<std::int32_t>(std::lround(y)),
                               chain[k].c};
            if (!river.points.empty() && river.points.back().x == p.x && river.points.back().y == p.y) {
                river.points.back().width_class = p.width_class;
                continue;
            }
            river.points.push_back(p);
        }
        if (river.points.size() < 2 || out.size() >= 65535U) {
            continue;
        }
        river.id = static_cast<std::uint16_t>(out.size() + 1);
        river.rank = river.points.back().width_class;
        river.key = "river-" + std::to_string(river.id);
        out.push_back(std::move(river));
    }
    return out;
}

// ---- map files ------------------------------------------------------------------------------------

Result<std::vector<River>, Error> read_map_rivers(const std::filesystem::path& map_file) {
    using R = Result<std::vector<River>, Error>;
    std::array<char, 8> head{};
    {
        std::ifstream in(map_file, std::ios::binary);
        if (!in) {
            return R::err(codec::make_error(migrate_error::kIo, "cannot open " + map_file.string()));
        }
        in.read(head.data(), static_cast<std::streamsize>(head.size()));
        if (in.gcount() != static_cast<std::streamsize>(head.size())) {
            return R::ok({});
        }
    }
    if (std::string_view(head.data(), 4) != "PMD2") {
        return R::ok({});  // PMD1 has no rivers
    }
    const auto kind = static_cast<std::uint16_t>(static_cast<std::uint8_t>(head[6]) |
                                                 (static_cast<std::uint8_t>(head[7]) << 8U));
    std::filesystem::path physical = map_file;
    if (kind == static_cast<std::uint16_t>(Pmd2Kind::provinces)) {
        physical = map_file.parent_path() / kPhysicalFileName;
    } else if (kind != static_cast<std::uint16_t>(Pmd2Kind::physical)) {
        return R::ok({});
    }
    Pmd2OpenOptions open;
    open.inspect = true;
    auto reader = Pmd2Reader::open_file(physical, open);
    if (!reader) {
        return R::err(reader.error());
    }
    const Pmd2ChunkId rvec = pmd2_chunk_id('R', 'V', 'E', 'C');
    const Pmd2ChunkInfo* info = reader.value().find(rvec);
    if (info == nullptr || info->version > 1) {
        return R::ok({});
    }
    auto blob = reader.value().read_blob(rvec);
    if (!blob) {
        return R::err(blob.error());
    }
    return decode_river_vectors(blob.value(), reader.value().header().minor > kPmd2KnownMinor);
}

}  // namespace pat::mapdata
