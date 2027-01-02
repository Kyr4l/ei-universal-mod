// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// The zone's navigation graph (the AIGRAPH node of its .mob: docs/file-formats/aigraph.md, read by um-multitool's
// mapedit/mob_file.hpp) and a path search on it. The game's server paths every unit on the same graph (NavGrid::FindPath
// 0x5B0D90, docs/game-exe/pathfinding.md 4.2 / 4.4): cells of 4 x 4 world units (8 x 8 tiles of 0.5), per unit class (layer)
// and cell the cost of a step to each of the 8 neighbours (0xFFFF: no step), the cell's representative tile (where a long path
// passes through the cell) and its connected component. The bot uses it only as an aid (is our body reachable, how long is the
// way, where to step when the hero is stuck); the server's own follow and pathing stay in charge.
//
// The search is a Dijkstra over the cells, as the game's (no heuristic: a step's cost is a tile-level distance between two
// representative tiles, which can be much shorter than the 4 units between the cells' centres, so no admissible estimate is
// cheap). The way returned runs through the representative tiles; its length is the polyline's, in world units.
// A point on a cell without any step (deep water, a cliff, a wall, outside the map) is moved to the nearest cell with steps
// within kSnapCells (8 units), as the game's FindFreeCellNear moves an order's goal (pathfinding.md 4.3); farther: no path.
// On z3xq1 every point inside the map snaps (the deepest water, 4.4 units at (142, 398), is a few cells wide: it snaps to its
// shore, which has no way to the arrival point, so "no way"); a point outside the map has none ("off the walkable area").
#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <queue>
#include <string>
#include <utility>
#include <vector>

#include "mapedit/mob_file.hpp" // um-multitool's .mob reader: finds the AIGRAPH node and checks its size

namespace nav {

// The heroes' layer. A unit's class is CUnitServer::ComputeMoveClasses 0x552FB0 (pathfinding.md 3.2): size <= 0.85 gives
// class 1..4 by its speed (< 0.6, < 1.2, < 1.9, more), and the heroes' speed value is not decoded yet. Classes 2-4 differ mostly
// in how deep a water they wade (step height 1 / 1.6 / 2.2 units, aigraph.md "Tile values"); class 2 wades the least, so its ways
// keep out of the water. On z3xq1 the three give the same way from the arrival point to (322, 52) (388 units, 77 cells), but a
// few cells are open on one and closed on another, so FindHeroPath asks 3 and 4 before it calls a place unreachable.
constexpr int kHeroLayer = 2;
constexpr int kHeroLayerMax = 4;
constexpr int kSnapCells = 2;
constexpr int kMaxCells = 1 << 20; // 1M cells (a 4096 x 4096-unit map): larger is not a real zone

struct Point { float x = 0, y = 0; };

struct Path {
    bool ok = false;
    std::vector<Point> points; // from the start to the goal (both as asked, or moved to the nearest cell with steps)
    float length = 0;          // world units along the points
    int cells = 0;             // graph cells crossed
    std::string why;           // when !ok
};

struct Graph {
    std::string name, file;    // the .mob's name (as the server named it) and the file read
    int w = 0, h = 0;          // cells
    std::vector<uint16_t> A;   // [layer][y][x][dir]
    std::vector<uint8_t> B;    // [layer][y][x]: representative tile x | y << 4 (tiles of 0.5 units inside the cell)
    std::vector<uint16_t> C;   // [layer][y][x]: connected component
    bool Loaded() const { return w > 0 && h > 0; }
    void Clear() { *this = Graph{}; }
    size_t Cell(int layer, int x, int y) const { return (static_cast<size_t>(layer) * h + y) * w + x; }
    bool Inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    uint16_t Cost(int layer, int x, int y, int dir) const { return Inside(x, y) ? A[Cell(layer, x, y) * 8 + dir] : 0xFFFF; }
    bool Walkable(int layer, int x, int y) const {
        if (!Inside(x, y)) return false;
        for (int d = 0; d < 8; ++d) if (Cost(layer, x, y, d) != 0xFFFF) return true;
        return false;
    }
    static int CellOf(float v) { return static_cast<int>(std::floor(v / 4.0f)); }
    Point Rep(int layer, int x, int y) const { // the representative tile's centre
        const uint8_t b = B[Cell(layer, x, y)];
        return {x * 4.0f + (b & 15) * 0.5f + 0.25f, y * 4.0f + (b >> 4) * 0.5f + 0.25f};
    }
    int WalkableCells(int layer) const { int n = 0; for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) n += Walkable(layer, x, y); return n; }
    int Components(int layer) const { // distinct components among the walkable cells
        std::vector<uint8_t> seen(65536, 0); int n = 0;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) if (Walkable(layer, x, y) && !seen[C[Cell(layer, x, y)]]) { seen[C[Cell(layer, x, y)]] = 1; ++n; }
        return n;
    }

    // The graph from a .mob's bytes (moved in: the file is dropped once the graph is copied out). False with `err` when the map has none.
    bool Load(std::vector<uint8_t>&& mobBytes, std::string& err) {
        Clear();
        mob::File f;
        f.bytes = std::move(mobBytes);
        if (!mob::Parse(f)) { err = f.error; return false; }
        if (!f.aiGraphAt) { err = f.aiGraphBytes ? "its AIGRAPH has an unknown size" : "it has no AIGRAPH"; return false; }
        if (static_cast<int64_t>(f.aiW) * f.aiH > kMaxCells) { err = "its AIGRAPH is too large"; return false; }
        w = f.aiW; h = f.aiH;
        const size_t n = static_cast<size_t>(w) * h * mob::kAiLayers;
        A.resize(n * 8); B.resize(n); C.resize(n);
        // Per layer and row: A (w x 8 u16), B (w bytes), C (w u16): mob_file.hpp's AiCost layout.
        const uint8_t* d = f.bytes.data() + f.aiGraphAt + 8;
        const size_t row = static_cast<size_t>(w) * 19;
        for (int k = 0; k < mob::kAiLayers; ++k)
            for (int y = 0; y < h; ++y) {
                const uint8_t* r = d + (static_cast<size_t>(k) * h + y) * row;
                for (int x = 0; x < w; ++x) {
                    const size_t c = Cell(k, x, y);
                    for (int dir = 0; dir < 8; ++dir) A[c * 8 + dir] = static_cast<uint16_t>(r[x * 16 + dir * 2] | (r[x * 16 + dir * 2 + 1] << 8));
                    B[c] = r[w * 16 + x];
                    C[c] = static_cast<uint16_t>(r[w * 17 + x * 2] | (r[w * 17 + x * 2 + 1] << 8));
                }
            }
        return true;
    }

    // The cell of (px, py) when it has steps, else the nearest one that has within kSnapCells (by the distance to its tile).
    bool Snap(int layer, float px, float py, int& cx, int& cy, bool& moved) const {
        cx = CellOf(px); cy = CellOf(py); moved = false;
        if (Walkable(layer, cx, cy)) return true;
        float best = 1e30f; int bx = 0, by = 0;
        for (int dy = -kSnapCells; dy <= kSnapCells; ++dy)
            for (int dx = -kSnapCells; dx <= kSnapCells; ++dx) {
                if (!Walkable(layer, cx + dx, cy + dy)) continue;
                const Point r = Rep(layer, cx + dx, cy + dy);
                const float dd = std::hypot(r.x - px, r.y - py);
                if (dd < best) { best = dd; bx = cx + dx; by = cy + dy; }
            }
        if (best > 1e29f) return false;
        cx = bx; cy = by; moved = true;
        return true;
    }

    Path FindPath(float fx, float fy, float tx, float ty, int layer = kHeroLayer) const {
        Path p;
        if (!Loaded()) { p.why = "no graph"; return p; }
        int sx, sy, gx, gy; bool sMoved, gMoved;
        if (!Snap(layer, fx, fy, sx, sy, sMoved)) { p.why = "the start is off the walkable area"; return p; }
        if (!Snap(layer, tx, ty, gx, gy, gMoved)) { p.why = "the goal is off the walkable area"; return p; }
        const size_t s = Cell(0, sx, sy), g = Cell(0, gx, gy), n = static_cast<size_t>(w) * h;
        std::vector<uint32_t> dist(n, UINT32_MAX);
        std::vector<int32_t> from(n, -1);
        using Item = std::pair<uint32_t, uint32_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
        dist[s] = 0; open.push({0, static_cast<uint32_t>(s)});
        while (!open.empty()) {
            const auto [dc, c] = open.top(); open.pop();
            if (dc != dist[c]) continue;
            if (c == g) break;
            const int x = static_cast<int>(c % w), y = static_cast<int>(c / w);
            for (int dir = 0; dir < 8; ++dir) {
                const uint16_t step = Cost(layer, x, y, dir);
                if (step == 0xFFFF) continue;
                const int nx = x + mob::kAiDx[dir], ny = y + mob::kAiDy[dir];
                if (!Inside(nx, ny)) continue;
                const size_t nc = static_cast<size_t>(ny) * w + nx;
                const uint32_t nd = dc + step;
                if (nd < dist[nc]) { dist[nc] = nd; from[nc] = static_cast<int32_t>(c); open.push({nd, static_cast<uint32_t>(nc)}); }
            }
        }
        if (dist[g] == UINT32_MAX) { p.why = "no way between them"; return p; }
        std::vector<size_t> cells;
        for (int64_t c = static_cast<int64_t>(g); c >= 0; c = from[static_cast<size_t>(c)]) cells.push_back(static_cast<size_t>(c));
        p.cells = static_cast<int>(cells.size());
        // The points: the start as asked (or its cell's tile when it was moved), the tiles of the cells between, the goal likewise.
        p.points.push_back(sMoved ? Rep(layer, sx, sy) : Point{fx, fy});
        for (size_t i = cells.size(); i-- > 0;) {
            if (i == cells.size() - 1 || i == 0) continue;
            p.points.push_back(Rep(layer, static_cast<int>(cells[i] % w), static_cast<int>(cells[i] / w)));
        }
        p.points.push_back(gMoved ? Rep(layer, gx, gy) : Point{tx, ty});
        if (sMoved) p.points.insert(p.points.begin(), Point{fx, fy});
        for (size_t i = 1; i < p.points.size(); ++i) p.length += std::hypot(p.points[i].x - p.points[i - 1].x, p.points[i].y - p.points[i - 1].y);
        p.ok = true;
        return p;
    }

    // Whether a hero can walk from one place to the other: on the heroes' layer, else on the deeper-wading classes too (a hero
    // of class 3 or 4 crosses fords that class 2 cannot), so the bot never gives up on a place the hero might reach.
    Path FindHeroPath(float fx, float fy, float tx, float ty) const {
        Path first;
        for (int layer = kHeroLayer; layer <= kHeroLayerMax; ++layer) {
            Path p = FindPath(fx, fy, tx, ty, layer);
            if (p.ok) return p;
            if (layer == kHeroLayer) first = p;
        }
        return first;
    }
};

// The point about `want` units along the way (between `minD` and `maxD` when the way allows: a tile of the way within that
// stretch, else the way itself cut at `want`); the goal when the way is shorter.
inline Point PointAhead(const Path& p, float minD, float want, float maxD) {
    if (p.points.empty()) return {};
    float at = 0, bestOff = 1e30f; size_t best = 0;
    for (size_t i = 1; i < p.points.size(); ++i) { // the tile closest to `want` inside [minD, maxD]
        at += std::hypot(p.points[i].x - p.points[i - 1].x, p.points[i].y - p.points[i - 1].y);
        if (at >= minD && at <= maxD && std::fabs(at - want) < bestOff) { bestOff = std::fabs(at - want); best = i; }
    }
    if (best) return p.points[best];
    if (at <= want) return p.points.back();
    at = 0;
    for (size_t i = 1; i < p.points.size(); ++i) { // none: the way cut at `want`
        const Point a = p.points[i - 1], b = p.points[i];
        const float seg = std::hypot(b.x - a.x, b.y - a.y);
        if (at + seg >= want && seg > 0) { const float t = (want - at) / seg; return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
        at += seg;
    }
    return p.points.back();
}

} // namespace nav
