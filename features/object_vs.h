#pragma once
// Sun Rays: what a vertex shader of the game says about the objects it draws. Every object shader of the game multiplies the vertex by one
// combined world x view x projection matrix, four registers K to K + 3, and holds the object's own model-to-world matrix in the three after them
// (K + 4 to K + 6), which its lighting needs. With both known, a draw can be issued again from any other view: K to K + 3 become
// that view x the world matrix, and nothing else changes. K differs from shader to shader, so it is read from the shader's own tokens.
// (Read in the running game: over 26,000 draws, the camera got back from K to K + 6 was the same one for every object of a frame.)
//
// Terrain, roads and grass are told apart by how they store a vertex: an object's position is four int16, xyz / w.
//
// Pure functions, no game reads and no device (tools/sun_windows_test checks them).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ObjectVs {

struct Info {
    bool ok = false;      // an object shader: the position is the vertex (and its bones) through one matrix
    int clip = -1;        // K: the first of the four registers of world x view x projection; the world matrix's rows follow it
    bool skinned = false; // bones, addressed by the vertex's blend indices: every register below K belongs to the draw
    bool morphs = false;  // a second position stream (the Sims' shape sliders); no object has one
    bool viaWorld = false; // the vertex goes through the world matrix first and K holds the view x projection alone (the Sims' own soft shadow)
    bool more = false;     // the position takes registers other than those (every register below K + 7 is kept with the draw, as for bones)
    bool sm3 = false;      // vs_3_0: it needs a ps_3_0 beside it
    bool parts = false;    // (not ok) many copies of a mesh in one draw, each with its place in the world and its turn (POSITION1 and 2): stairs and railings in a room
};

enum Usage : uint32_t { kPosition = 0, kBlendWeight = 1, kBlendIndices = 2, kNormal = 3, kTangent = 6 };

namespace detail {
enum Type : uint32_t { kTemp = 0, kInput = 1, kConst = 2, kAddr = 3, kRastOut = 4, kOutput = 6 };
struct Param {
    uint32_t type = 99, num = 0, mask = 0;
    bool rel = false;
    uint32_t mod = 0;  // of a source (a minus sign and the like)
    uint32_t swz = 0; // of a source: two bits for each part
};
inline Param Read(uint32_t t) { return {((t >> 28) & 7u) | ((t >> 8) & 0x18u), t & 0x7FFu, (t >> 16) & 0xFu, (t & 0x2000u) != 0, (t >> 24) & 0xFu, (t >> 16) & 0xFFu}; }
struct Op {
    uint32_t code = 0;
    Param dst;
    Param src[4];
    int srcN = 0;
};
} // namespace detail

// `tokens`: the shader as the runtime holds it (vs_2_0 to vs_3_0), `count` dwords, ending with the end token
inline Info Analyse(const uint32_t* tokens, size_t count) {
    using namespace detail;
    Info r;
    if (!tokens || count < 3 || (tokens[0] >> 16) != 0xFFFEu || ((tokens[0] >> 8) & 0xFFu) < 2) return r;
    uint32_t inUse[16] = {}, outPos = 0; // the usage of each input (usage | index << 8, plus one; 0 not declared), the position output (vs_3_0)
    bool haveOut = false, flow = false, literal[256] = {};
    std::vector<Op> ops;
    for (size_t i = 1; i < count;) {
        const uint32_t t = tokens[i], code = t & 0xFFFFu;
        if (code == 0xFFFFu) break;
        const size_t len = code == 0xFFFEu ? (t >> 16) & 0x7FFFu : (t >> 24) & 0xFu;
        if (i + 1 + len > count) return r;
        const uint32_t* a = tokens + i + 1;
        i += 1 + len;
        if (code == 0x51u && len > 0 && Read(a[0]).num < 256) literal[Read(a[0]).num] = true; // (a def: the shader's own number, not a register the game sets)
        if (code == 0xFFFEu || code == 0x51u || code == 0x30u || code == 0x2Fu || len == 0) continue; // (a comment, the literals; no operand)
        if (code == 0x1Fu) { // dcl
            if (len < 2) return r;
            const Param p = Read(a[1]);
            const uint32_t usage = a[0] & 0x1Fu, index = (a[0] >> 16) & 0xFu;
            if (p.type == kInput && p.num < 16) inUse[p.num] = (usage | (index << 8)) + 1;
            if (p.type == kOutput && usage == kPosition && index == 0) outPos = p.num, haveOut = true;
            continue;
        }
        Op op;
        op.code = code;
        size_t k = 0;
        if (code == 0x28u || code == 0x29u || code == 0x26u || code == 0x1Bu || code == 0x19u) { // (if, ifc, rep, loop, call: no result)
            flow = true;
            continue;
        }
        op.dst = Read(a[k++]);
        if (op.dst.rel) k++;
        while (k < len && op.srcN < 4) {
            op.src[op.srcN] = Read(a[k++]);
            if (op.src[op.srcN].rel) k++; // (the address register's own token)
            op.srcN++;
        }
        ops.push_back(op);
    }
    // the four dot products that make the position: written to it, or to a register that is then copied there (a shader that also needs the place on the screen)
    const auto isPos = [&](const Param& p) { return (p.type == kRastOut && p.num == 0) || (haveOut && p.type == kOutput && p.num == outPos); };
    int reg[4] = {-1, -1, -1, -1};
    uint32_t from = 0;
    size_t first = ops.size(), last = 0;
    int found = 0;
    for (size_t i = 0; i < ops.size(); i++) {
        if (!isPos(ops[i].dst)) continue;
        for (uint32_t b = 0; b < 4; b++) {
            if (!(ops[i].dst.mask & (1u << b))) continue;
            size_t at = i;
            uint32_t part = b;
            for (int hop = 0; ops[at].code == 1; hop++) { // (a copy: back to what wrote that part of its source)
                const Op& copy = ops[at];
                if (hop == 4 || copy.srcN != 1 || copy.src[0].type != kTemp || copy.src[0].mod != 0) return r;
                part = (copy.src[0].swz >> (2 * part)) & 3u;
                size_t w = at;
                while (w-- > 0)
                    if (ops[w].dst.type == kTemp && ops[w].dst.num == copy.src[0].num && (ops[w].dst.mask & (1u << part))) break;
                if (w >= at) return r;
                at = w;
            }
            const Op& o = ops[at];
            if (o.code != 9 || o.dst.mask != (1u << part) || o.srcN != 2 || reg[b] >= 0) return r; // (dp4 only, each part once)
            const bool second = o.src[1].type == kConst;
            const Param &m = o.src[second ? 1 : 0], &v = o.src[second ? 0 : 1];
            if (m.type != kConst || m.rel || v.type != kTemp || (found && v.num != from)) return r;
            from = v.num;
            reg[b] = static_cast<int>(m.num);
            first = std::min(first, at), last = std::max(last, at);
            found++;
        }
    }
    if (found != 4) return r;
    for (size_t i = first; i < last; i++)
        if (ops[i].dst.type == kTemp && ops[i].dst.num == from) return r; // (the four must read one and the same vertex)
    for (int c = 1; c < 4; c++)
        if (reg[c] != reg[0] + c) return r;
    if (reg[0] + 7 > 256) return r;
    // what that vertex is made of: the inputs it takes, and whether a register is addressed by one (bones)
    if (from >= 32) return r;
    uint32_t live[32] = {}, usages = 0; // the parts of each temp still to be traced
    live[from] = 0xFu;
    bool rel = false, addr = false, perW = false, elsewhere = false;
    for (size_t i = first; i-- > 0;) {
        const Op& o = ops[i];
        uint32_t made = o.dst.type == kTemp && o.dst.num < 32 ? live[o.dst.num] & o.dst.mask : 0;
        if (!made && !(o.dst.type == kAddr && addr)) continue;
        if (made && !flow) live[o.dst.num] &= ~made; // (written in a branch: what was there before may count too)
        if (!made) made = o.dst.mask;
        elsewhere |= o.code == 9; // (through one matrix more before the camera's: a houseboat, its copies placed on the boat)
        for (int s = 0; s < o.srcN; s++) {
            const Param& p = o.src[s];
            if (p.rel) addr = true;
            if (p.type == kTemp && p.num < 32) { // which parts of it were read: a dot product takes three or four, a scalar operation one, the others those they make
                const bool each = o.code == 1 || o.code == 2 || o.code == 3 || o.code == 4 || o.code == 5 || o.code == 0x2Eu || (o.code >= 0x0A && o.code <= 0x0D) || o.code == 0x12u || o.code == 0x13u || o.code == 0x23u;
                const uint32_t take = o.code == 8 ? 7u : (each ? made : 0xFu);
                for (uint32_t b = 0; b < 4; b++)
                    if (take & (1u << b)) live[p.num] |= 1u << ((p.swz >> (2 * b)) & 3u);
            }
            if (p.type == kConst && p.rel) rel = true;
            else if (p.type == kConst && static_cast<int>(p.num) >= reg[0] + 4 && static_cast<int>(p.num) <= reg[0] + 6 && !literal[p.num]) r.viaWorld = true;
            else if (p.type == kConst && !literal[p.num & 255u]) r.more = true;
            if (p.type != kInput) continue;
            const uint32_t u = p.num < 16 ? inUse[p.num] : 0;
            if (!u) return r;
            const uint32_t usage = (u - 1) & 0xFFu, index = (u - 1) >> 8;
            if (usage == kPosition && index == 0 && o.code == 6 && p.swz == 0xFFu) perW = true; // (rcp of its w)
            if (usage == kPosition && index == 0) usages |= 1;
            else if (usage == kPosition && index == 1) usages |= 2, elsewhere |= p.swz == 0x55u; // (its height by itself: a post drawn out from there to a height of the draw's own)
            else if (usage == kPosition && index == 2) usages |= 8;
            else if (usage == kBlendIndices) usages |= 4;
            else if (usage != kBlendWeight && usage != kNormal && usage != kTangent) return r; // (placed by something else: a leaf card, an instance)
        }
    }
    if (!(usages & 1) || !perW) return r;
    const bool indexed = (usages & 4) != 0;
    if (rel != indexed) return r;                // (a palette picked by the position's own w: several objects in one draw)
    bool rows[3] = {}; // (in a room: its light is read by two rows more over the vertex's place, no whole matrix)
    for (const Op& o : ops)
        for (int s = 0; s < o.srcN; s++)
            if (const int row = static_cast<int>(o.src[s].num) - reg[0] - 4; o.code == 9 && o.src[s].type == kConst && row >= 0 && row < 3) rows[row] = true;
    r.parts = !indexed && !elsewhere && (usages & 10) == 10 && rows[0] && rows[1] && !rows[2];
    if ((usages & 8) || (!indexed && (usages & 2))) return r; // (a second position without bones: one draw of many copies)
    r.ok = true;
    r.clip = reg[0];
    r.skinned = indexed;
    r.morphs = (usages & 2) != 0;
    r.sm3 = ((tokens[0] >> 8) & 0xFFu) >= 3;
    return r;
}

// Whether a pixel shader throws pixels away by itself (texkill): its object is cut out, and its shadow needs that shader too
inline bool Kills(const uint32_t* tokens, size_t count) {
    for (size_t i = 1; i < count;) {
        const uint32_t t = tokens[i], code = t & 0xFFFFu;
        if (code == 0xFFFFu) return false;
        if (code == 0x41u) return true;
        i += 1 + (code == 0xFFFEu ? (t >> 16) & 0x7FFFu : (t >> 24) & 0xFu);
    }
    return false;
}

// The pictures a pixel shader reads, a bit for each sampler
inline uint16_t Samplers(const uint32_t* tokens, size_t count) {
    uint16_t r = 0;
    for (size_t i = 1; i < count;) {
        const uint32_t t = tokens[i], code = t & 0xFFFFu;
        if (code == 0xFFFFu) break;
        const size_t len = code == 0xFFFEu ? (t >> 16) & 0x7FFFu : (t >> 24) & 0xFu;
        if (code == 0x1Fu && len >= 2 && i + 2 < count) {
            const detail::Param p = detail::Read(tokens[i + 2]);
            if (p.type == 10 && p.num < 16) r = static_cast<uint16_t>(r | (1u << p.num));
        }
        i += 1 + len;
    }
    return r;
}

} // namespace ObjectVs
