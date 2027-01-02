"""Uebernimmt die plattformneutralen Teile aus khdays-port (MIT, siehe LICENSE dort) nach build/port und passt sie an:
DS-Adressen werden auf den verschobenen DS-Speicher des 3DS umgelenkt.

Aufruf: python tools/port_sources.py
"""
import re
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
PORT = HERE.parent / "khdays-port" / "port"
OUT = HERE / "build" / "port"

# Uebersetzt werden diese; Kopfdateien kommen alle mit.
SOURCES = """
hal/*.c
gpu/gpu2d.c gpu/gpu3d.c gpu/vram_map.c gpu/texdecode.c
gfx/g3d_geometry.c gfx/g3d_interp.c
runtime/core/arm7.c runtime/core/boot.c runtime/core/card.c runtime/core/io_regs.c
sound/channels.c sound/stream_reader.c sound/snd7_*.c
runtime/core/pxi.c runtime/core/threads.c runtime/core/vram.c runtime/core/origin.c
runtime/mods/model*.cpp runtime/mods/names.cpp runtime/mods/face.cpp runtime/mods/room_animation.cpp
runtime/mods/secondary/*.cpp
runtime/camera/*.c runtime/input/analog.c
runtime/net/net_session.c runtime/core/sha1.c
""".split()

AFFINE = """inline Mat mul(const Mat &a, const Mat &b)
{
    if (a[3] == 0.0F && a[7] == 0.0F && a[11] == 0.0F && a[15] == 1.0F && b[3] == 0.0F && b[7] == 0.0F && b[11] == 0.0F &&
        b[15] == 1.0F) {
        Mat q;
        const float a0 = a[0], a1 = a[1], a2 = a[2], a4 = a[4], a5 = a[5], a6 = a[6], a8 = a[8], a9 = a[9], a10 = a[10];
        for (int c = 0; c < 16; c += 4) {
            const float x = b[c], y = b[c + 1], z = b[c + 2];
            q[c] = a0 * x + a4 * y + a8 * z;
            q[c + 1] = a1 * x + a5 * y + a9 * z;
            q[c + 2] = a2 * x + a6 * y + a10 * z;
            q[c + 3] = 0.0F;
        }
        q[12] += a[12];
        q[13] += a[13];
        q[14] += a[14];
        q[15] = 1.0F;
        return q;
    }
    Mat r{};
"""
AFFINE4 = AFFINE.replace("inline Mat mul(const Mat &a, const Mat &b)\n{", "Mat4 mul(const Mat4& a, const Mat4& b) {").replace("Mat q;", "Mat4 q;").replace("    Mat r{};\n", "")
INVERSE4 = """Mat4 inverse(const Mat4& m) {
    if (m[3] == 0.0F && m[7] == 0.0F && m[11] == 0.0F && m[15] == 1.0F) {
        const float a = m[5] * m[10] - m[9] * m[6], b = m[9] * m[2] - m[1] * m[10], c = m[1] * m[6] - m[5] * m[2];
        const float det = m[0] * a + m[4] * b + m[8] * c;
        if (det != 0.0F) {
            const float d = 1.0F / det;
            Mat4 q;
            q[0] = a * d;
            q[1] = b * d;
            q[2] = c * d;
            q[4] = (m[8] * m[6] - m[4] * m[10]) * d;
            q[5] = (m[0] * m[10] - m[8] * m[2]) * d;
            q[6] = (m[4] * m[2] - m[0] * m[6]) * d;
            q[8] = (m[4] * m[9] - m[8] * m[5]) * d;
            q[9] = (m[8] * m[1] - m[0] * m[9]) * d;
            q[10] = (m[0] * m[5] - m[4] * m[1]) * d;
            q[12] = -(q[0] * m[12] + q[4] * m[13] + q[8] * m[14]);
            q[13] = -(q[1] * m[12] + q[5] * m[13] + q[9] * m[14]);
            q[14] = -(q[2] * m[12] + q[6] * m[13] + q[10] * m[14]);
            q[3] = q[7] = q[11] = 0.0F;
            q[15] = 1.0F;
            return q;
        }
    }
"""
INVERSE_PARTS = "inline Mat inverse(const Mat &m)\n{\n" + INVERSE4.split("{\n", 1)[1].split("    Mat4 inv{};")[0].replace("Mat4", "Mat")
SKIN_H = """struct KhdaysG3dMaterial;
int khdays_g3d_mod_skin(const void *skin, const float *pose, int joints, const float proj[16], const struct KhdaysG3dMaterial *m,
                        uint32_t attr, uint32_t tex, int32_t replacement, const float uv[4], int translucent_, float ymin,
                        float ymax);
/* Bodenschatten fuer die naechsten Netze; dark 0..31 */
void khdays_g3d_mod_shade(const float up[3], const float way[3], const float floor[3], int dark);
"""
WELD = '''
// 3DS: gleiche Ecken eines Netzes zusammengelegt, ungenutzte weggelassen
static void weld(Mesh &mesh)
{
    using Vertex = khdays::assets::NeutralVertex;
    static_assert(std::has_unique_object_representations_v<std::array<char, sizeof(Vertex)>>);
    const auto hash = [&](std::uint32_t i) {
        const auto *w = reinterpret_cast<const unsigned char *>(&mesh.vertices[i]);
        std::uint32_t h = 2166136261U;
        for (std::size_t k = 0; k < sizeof(Vertex); ++k)
            h = (h ^ w[k]) * 16777619U;
        return static_cast<std::size_t>(h);
    };
    const auto same = [&](std::uint32_t a, std::uint32_t b) {
        return std::memcmp(&mesh.vertices[a], &mesh.vertices[b], sizeof(Vertex)) == 0;
    };
    std::unordered_map<std::uint32_t, std::uint32_t, decltype(hash), decltype(same)> place(64, hash, same);
    std::vector<Vertex> kept;
    for (auto &i : mesh.indices) {
        const auto [at, fresh] = place.emplace(i, static_cast<std::uint32_t>(kept.size()));
        if (fresh)
            kept.push_back(mesh.vertices[i]);
        i = at->second;
    }
    mesh.vertices = std::move(kept);
}
'''

# Datei -> [(vorher, nachher)]; jede Stelle muss genau so vorkommen.
ROOM = r'''// 3DS: Speicher und Rechenzeit sind knapp (16 MB Heap; 16,7 ms je Bild).
extern "C" int kh_mods_space(void);
extern "C" void kh_mods_texture_drop(int id);
extern "C" void kh_log(const char *format, ...);

namespace {
struct Use {
    u32 seen = 0;       // das letzte Bild, in dem es gezeichnet wurde
    unsigned draws = 0; // seit dem letzten Blick
    float crowd = 0.0F; // so oft je Bild, als es abgestellt wurde (0: es ist an)
};
std::unordered_map<const Model *, Use> uses;

// Platz fuer noch ein Modell; dafuer gehen die, die am laengsten nicht zu sehen waren
std::unordered_map<std::string, u32> later; // hier fehlte Speicher: ab diesem Bild noch einmal
bool make_room(u32 now, bool force = false)
{
    if (!force && kh_later_waiting() > 0) // das Freigegebene ist noch nicht frei
        return kh_mods_space() != 0;
    while (force || !kh_mods_space()) {
        auto old = models.end();
        for (auto i = models.begin(); i != models.end(); ++i)
            if (i->second && now - uses[i->second.get()].seen > 180U && i->second->name.rfind("ba/ch/ro/", 0) != 0 && i->second->name.rfind("ba/ch/r2/", 0) != 0 &&
                (old == models.end() || now - uses[i->second.get()].seen > now - uses[old->second.get()].seen))
                old = i;
        if (old == models.end())
            return false;
        const Model *const m = old->second.get();
        kh_log("KH2-Modelle: %s wird freigegeben", m->name.c_str());
        for (const Mesh &mesh : m->meshes) {
            kh_skin_free(mesh.kh_skin);
            kh_mods_texture_drop(mesh.replacement);
            for (const auto &picture : mesh.frame_pictures)
                kh_mods_texture_drop(picture.replacement);
        }
        std::erase_if(kh2_actors, [&](const auto &e) { return e.second.model == m; });
        uses.erase(m);
        models.erase(old);
        return false; // beim naechsten Bild wieder fragen
    }
    return true;
}

// Zu viele Figuren fuer ein fluessiges Bild: die Art, die am oeftesten da ist, zeigt Days selbst, bis es halb so viele sind
bool too_many(const Model &m, u32 now)
{
    static u32 looked;
    static unsigned long long before;
    Use &use = uses[&m];
    use.seen = now;
    ++use.draws;
    if (const u32 frames = now - looked; frames >= 30U) {
        const unsigned long long ticks = kh_model_ticks[0] + kh_model_ticks[1] + kh_model_ticks[2];
        const float ms = ticks >= before ? static_cast<float>(ticks - before) / 268111.9F / static_cast<float>(frames) : 0.0F;
        Use *most = nullptr;
        const Model *which = nullptr;
        for (auto &[model, u] : uses) {
            const float each = static_cast<float>(u.draws) / static_cast<float>(frames);
            if (u.crowd > 0.0F && each <= u.crowd * 0.5F)
                u.crowd = 0.0F;
            if (u.crowd == 0.0F && each > 1.2F && model->name.rfind("ba/ch/r", 0) != 0 && (most == nullptr || u.draws > most->draws))
                most = &u, which = model;
        }
        if (ms > 10.0F && frames < 120U && most != nullptr) {
            most->crowd = static_cast<float>(most->draws) / static_cast<float>(frames);
            kh_log("KH2-Modelle: %.1f ms je Bild, %s vorerst wie in Days (%.1f je Bild)", static_cast<double>(ms),
                   which->name.c_str(), static_cast<double>(most->crowd));
        }
        for (auto &e : uses)
            e.second.draws = 0;
        before = ticks;
        looked = now;
    }
    return use.crowd > 0.0F;
}
} // namespace

'''
WHOLE = r'''// 3DS: ein Netz am Stueck an Kern 2 (source/skin.c); false: Ecke fuer Ecke auf dem Hauptkern
static bool skinned(const Mesh &mesh, uint32_t attr, uint32_t tex, const Mesh::Picture &picture,
                    const std::array<float, 2> &offset, const Mat &unskinned, const float *proj, float ymin, float ymax)
{
    const std::size_t joints = skin.size();
    if (mesh.sky != 0 || mesh.vertices.size() > 65535)
        return false;
    if (!mesh.kh_tried) {
        mesh.kh_tried = true;
        std::vector<std::uint16_t> index;
        std::vector<KhSkinVert> verts(mesh.vertices.size());
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            uint32_t same;
            if (triangle_attr(mesh, t, 0, same))
                for (std::size_t k = 0; k < 3; ++k)
                    index.push_back(static_cast<std::uint16_t>(mesh.indices[t + k]));
        }
        for (std::size_t i = 0; i < verts.size(); ++i) {
            const auto &v = mesh.vertices[i];
            KhSkinVert &o = verts[i];
            float total = 0.0F;
            int n = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                o.p[k] = v.position[k];
                o.n[k] = v.normal[k];
            }
            if (const float l = length(v.normal); l > 1e-6F)
                for (float &x : o.n)
                    x /= l;
            o.u = v.texcoord[0];
            o.v = v.texcoord[1];
            for (std::size_t k = 0; k < 4; ++k)
                o.rgba[k] = k == 3 && mesh.vertex_alpha != VertexAlpha::blended ? 255 : v.color[k];
            for (std::size_t w = 0; w < 4; ++w) {
                if (v.weights[w] <= 0.0F)
                    continue;
                int at = n++;
                for (; at > 0 && o.weight[at - 1] < v.weights[w]; --at) {
                    o.weight[at] = o.weight[at - 1];
                    o.joint[at] = o.joint[at - 1];
                }
                o.weight[at] = v.weights[w];
                o.joint[at] = static_cast<std::uint16_t>(v.joints[w] < joints ? v.joints[w] : joints);
                total += v.weights[w];
            }
            if (n == 0) {
                o.weight[0] = total = 1.0F;
                o.joint[0] = static_cast<std::uint16_t>(joints);
            }
            for (float &w : o.weight)
                w /= total;
        }
        mesh.kh_skin = kh_skin_make(verts.data(), static_cast<int>(verts.size()), index.data(),
                                    static_cast<int>(index.size()), static_cast<int>(joints) + 1);
    }
    if (mesh.kh_skin == nullptr)
        return false;
    const float uv[4] = {1.0F / picture.w, offset[0] / picture.w, -1.0F / picture.h, 1.0F - offset[1] / picture.h};
    skin.push_back(unskinned);
    float upright[16];
    kh_upright(proj, skin.front(), upright);
    const int done = khdays_g3d_mod_skin(mesh.kh_skin, skin.front().data(), static_cast<int>(skin.size()), upright, &material, attr,
                                         tex, picture.replacement, uv,
                                         picture.translucent || mesh.vertex_alpha == VertexAlpha::blended, ymin, ymax);
    skin.pop_back();
    return done != 0;
}

// Ob ueberhaupt etwas von der Figur ins Bild ragt, und zwischen welchen Zeilen
static bool in_view(const Model &m, const Mat &proj, float &ymin, float &ymax)
{
    constexpr float kAround = 1.2F; // so weit reicht eine Figur hoechstens ueber ihre Gelenke hinaus (Meter)
    const float ax = kAround * std::fabs(proj[0]), ay = kAround * std::fabs(proj[5]);
    unsigned outside = 31;
    ymin = 1e9F;
    ymax = -1e9F;
    for (std::size_t j = 0; j < m.joints.size() && j < skin.size(); ++j) {
        const auto p = point(skin[j], m.joints[j].head);
        const float x = proj[0] * p[0] + proj[4] * p[1] + proj[8] * p[2] + proj[12];
        const float y = proj[1] * p[0] + proj[5] * p[1] + proj[9] * p[2] + proj[13];
        const float w = proj[3] * p[0] + proj[7] * p[1] + proj[11] * p[2] + proj[15];
        const float side = std::fmax(w, 0.0F) * 1.25F + ax, height = std::fmax(w, 0.0F) + ay;
        outside &= (x > side ? 1U : 0U) | (x < -side ? 2U : 0U) | (y > height ? 4U : 0U) | (y < -height ? 8U : 0U) |
                   (w < -kAround ? 16U : 0U);
        if (w > 0.01F) {
            const float line = 96.0F - 96.0F * y / w;
            ymin = std::fmin(ymin, line);
            ymax = std::fmax(ymax, line);
        }
    }
    return outside == 0;
}

'''
SEAT = '''// 3DS: sitzt die Figur? Ein Oberschenkel zeigt mehr als 50 Grad vom Lot der Figur weg.
static bool kh_seated(const Model &m, const Mat &root)
{
    const auto at = [&](int j) {
        const auto i = static_cast<std::size_t>(j);
        const Mat w = mul(skin[i], m.kh2_rest.size() == m.joints.size() ? m.kh2_rest[i] : inverse(m.joints[i].inverse_bind));
        return std::array<float, 3>{w[12], w[13], w[14]};
    };
    for (std::size_t side = 0; side < 4; side += 2) {
        const int thigh = m.kh_legs[side], calf = m.kh_legs[side + 1];
        if (thigh < 0 || calf < 0)
            return false;
        const auto a = at(thigh), b = at(calf);
        const std::array<float, 3> d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float down = -(d[0] * root[4] + d[1] * root[5] + d[2] * root[6]);
        if (down < 0.643F * length(d) * length({root[4], root[5], root[6]}))
            return true;
    }
    return false;
}

'''
AGAIN = '''// 3DS: ferne oder unsichtbare Gegner bewegen sich nur bei jeder zweiten 3D-Liste neu; dazwischen traegt ihr Platz die
// letzte Haltung weiter. Andere Figuren ohne Waffe in der Hand (die Organisation im Schloss) ebenso, in der Naehe aber nur, solange
// sie fast stillhalten. Roxas und alle mit Waffe rechnen immer.
struct KhKept {
    Mat back;                // vom Platz der Figur weg
    std::vector<Mat> skin;
    std::remove_reference_t<decltype(node_results[drawn_object])> results;
    const void *model = nullptr;
    u32 vblank = 0;
    int age = 0;
    u32 turn = 0; // im Gedraenge rechnen die Figuren abwechselnd
    std::vector<std::array<float, 3>> places; // die Gelenke von Days, von der Figur aus gesehen
};
static std::map<const void *, KhKept> kh_kept;
static u32 kh_turns, kh_picture_at, kh_picture;
static int kh_here, kh_crowd; // Figuren in dieser und in der vorigen 3D-Liste

static void kh_count(void)
{
#ifdef KH_NO_CROWD
    return;
#endif
    const u32 now = kh_skin_round();
    if (now != kh_picture_at) {
        kh_picture_at = now;
        ++kh_picture;
        kh_crowd = kh_here;
        kh_here = 0;
    }
    ++kh_here;
}
static bool in_view(const Model &m, const Mat &proj, float &ymin, float &ymax);

static bool kh_may_keep(const Model &m)
{
    if (drawn_object == nullptr || m.secondary || m.own || m.own_motion || !m.held_name.empty() || m.name.rfind("ba/ch/r", 0) == 0)
        return false;
    return std::all_of(m.kh2_weapon.begin(), m.kh2_weapon.end(), [](int j) { return j < 0; });
}

// Wo die Gelenke von Days stehen und wohin sie zeigen, von der Figur aus (Meter)
static void kh_places(const Model &m, const Mat &back, std::vector<std::array<float, 3>> &out)
{
    out.clear();
    for (std::size_t g = 0; g < node_move.size(); ++g) {
        if (!node_sent[g])
            continue;
        const Mat at = mul(back, node_matrix[g]);
        const float x = length({at[0], at[1], at[2]}), y = length({at[4], at[5], at[6]});
        const float a = x > 1e-9F ? 0.12F / x : 0.0F, b = y > 1e-9F ? 0.12F / y : 0.0F;
        out.push_back({at[12] * m.scale + at[0] * a, at[13] * m.scale + at[1] * a, at[14] * m.scale + at[2] * a});
        out.push_back({at[12] * m.scale + at[4] * b, at[13] * m.scale + at[5] * b, at[14] * m.scale + at[6] * b});
    }
}
static bool kh_still(const Model &m, const Mat &root, const KhKept &k, float most)
{
    static std::vector<std::array<float, 3>> now;
    kh_places(m, inverse(root), now);
    if (now.size() != k.places.size())
        return false;
    for (std::size_t i = 0; i < now.size(); ++i) {
        const float x = now[i][0] - k.places[i][0], y = now[i][1] - k.places[i][1], z = now[i][2] - k.places[i][2];
        if (x * x + y * y + z * z > most * most)
            return false;
    }
    return true;
}

static bool kh_again(const Model &m, const Mat &root, const Mat &proj)
{
    if (!kh_may_keep(m))
        return false;
    const auto it = kh_kept.find(drawn_object);
    const u32 now = khdays_events_vblank_count();
    if (it == kh_kept.end() || it->second.model != &m || now - it->second.vblank > 18U)
        return false;
    KhKept &k = it->second;
    const Mat by = mul(root, k.back);
    skin.resize(k.skin.size());
    for (std::size_t j = 0; j < k.skin.size(); ++j)
        skin[j] = mul(by, k.skin[j]);
    float top, low;
    const float away = root[12] * root[12] + root[13] * root[13] + root[14] * root[14];
    if (!saved_joints.empty() || !m.kh2_motions || m.name.rfind("Ms/", 0) != 0) { // kein Gegner
        if (in_view(m, proj, top, low)) {
            if (std::find(m.face.speakers.begin(), m.face.speakers.end(), dialogue_speaker) != m.face.speakers.end())
                return false; // spricht gerade
            // in der Ferne faellt jede zweite Haltung nicht auf; naeher nur, was sich um Millimeter bewegt
            if (!(k.age < 1 && away > 64.0F) && !(k.age < 3 && kh_still(m, root, k, away > 16.0F ? 0.006F : 0.003F)))
                return false;
        } else if (k.age >= 8) {
            return false;
        }
    } else if (k.age >= 3) {
        return false;
    } else if (in_view(m, proj, top, low)) {
        const bool full = kh_crowd >= 4; // ab vier Figuren auch die nahen Gegner
        const float near = full ? 2.5F : 7.0F;
        if (k.age >= 1 || away < near * near || (full && ((kh_picture ^ k.turn) & 1U) != 0U))
            return false;
    }
    ++k.age;
    auto &results = node_results[drawn_object];
    results = k.results;
    for (auto &r : results)
        if (r.first)
            r.second = mul(by, r.second);
    return true;
}

static void kh_keep(const Model &m, const Mat &root)
{
    if (!kh_may_keep(m))
        return;
    const u32 now = khdays_events_vblank_count();
    if (kh_kept.size() > 24U)
        std::erase_if(kh_kept, [&](const auto &e) { return now - e.second.vblank > 60U; });
    KhKept &k = kh_kept[drawn_object];
    if (k.model == nullptr)
        k.turn = kh_turns++;
    k.back = inverse(root);
    k.skin = skin;
    k.results = node_results[drawn_object];
    kh_places(m, k.back, k.places);
    k.model = &m;
    k.vblank = now;
    k.age = 0;
}

'''
SHADE = '''// 3DS: Bodenschatten der Figur, die jetzt gezeichnet wird: Ebene und Lichtrichtung im Raum ihrer Netze (source/mods.c)
extern "C" int kh_shadow_floor(float x, float z, float *y);
static void kh_shade(const Mat &root)
{
    float camera[16], y = 0.0F;
    khdays_g3d_mod_shade(nullptr, nullptr, nullptr, 0);
    if (!khdays_g3d_camera(camera))
        return;
    Mat view;
    std::copy(camera, camera + 16, view.begin());
    const auto at = point(inverse(view), {root[12], root[13], root[14]});
    if (!kh_shadow_floor(at[0], at[2], &y))
        return;
    const float high = std::fmax(0.0F, at[1] - y);
    const int dark = static_cast<int>(13.0F - high * 1.5F); // hoch in der Luft schwaecher
    const auto up = vec(view, {0.0F, 1.0F, 0.0F}), way = vec(view, {0.28F, -1.0F, -0.18F}),
               ground = point(view, {at[0], y + 0.012F, at[2]});
    khdays_g3d_mod_shade(up.data(), way.data(), ground.data(), std::max(dark, 5));
}

'''
MESH = r'''/* 3DS: die naechsten Netze werfen einen Schatten auf die Ebene durch `floor` (alles im Raum der Netze); dark 0: keinen */
static struct { float up[3], way[3], floor[3]; int dark; } shade;
void khdays_g3d_mod_shade(const float up[3], const float way[3], const float floor[3], int dark)
{
    shade.dark = dark;
    if (dark == 0) return;
    memcpy(shade.up, up, sizeof(shade.up));
    memcpy(shade.way, way, sizeof(shade.way));
    memcpy(shade.floor, floor, sizeof(shade.floor));
}

static void add_shade(const float c[16], int number, uint32_t tex, int32_t replacement, float ymax)
{
    /* q = (x, y, w) = A p + a haengt nur vom Ort ab: daraus t, wie weit der Punkt bis zum Boden rutscht */
    const float *const r[3] = {c, c + 4, c + 12};
    const float down = shade.up[0] * shade.way[0] + shade.up[1] * shade.way[1] + shade.up[2] * shade.way[2];
    const float at = shade.up[0] * shade.floor[0] + shade.up[1] * shade.floor[1] + shade.up[2] * shade.floor[2];
    float cross[3][3], det, f[3], drop[4], plane[4], shift = 0;
    Polygon *p;
    for (int i = 0; i < 3; ++i) {
        const float *const u = r[(i + 1) % 3], *const v = r[(i + 2) % 3];
        cross[i][0] = u[1] * v[2] - u[2] * v[1];
        cross[i][1] = u[2] * v[0] - u[0] * v[2];
        cross[i][2] = u[0] * v[1] - u[1] * v[0];
    }
    det = r[0][0] * cross[0][0] + r[0][1] * cross[0][1] + r[0][2] * cross[0][2];
    if (det == 0 || down > -0.05f) return;
    for (int i = 0; i < 3; ++i) { /* -up / down durch A zurueck */
        f[i] = -(cross[i][0] * shade.up[0] + cross[i][1] * shade.up[1] + cross[i][2] * shade.up[2]) / (det * down);
        shift += f[i] * r[i][3];
    }
    plane[0] = f[0] * 4096.0f;
    plane[1] = f[1] * 4096.0f;
    plane[2] = at / down - shift;
    plane[3] = f[2] * 4096.0f;
    for (int i = 0; i < 4; ++i) drop[i] = (c[i * 4] * shade.way[0] + c[i * 4 + 1] * shade.way[1] + c[i * 4 + 2] * shade.way[2]) / 4096.0f;
    number = kh_skin_shadow(number, drop, plane);
    if (number < 0) return;
    p = &building->polys[building->npolys++];
    memset(p, 0, sizeof(*p));
    p->flags = KHDAYS_G3D_MOD | KHDAYS_G3D_MESH;
    p->attr = 0x3e0040c0u | (uint32_t)shade.dark << 16;
    p->tex = replacement >= 0 ? tex : 0;
    p->replacement = replacement;
    p->first = number;
    p->count = 3;
    p->translucent = 1;
    p->ymin = 0;
    p->ymax = ymax;
}

/* 3DS: ein Netz, das Kern 2 verformt (source/skin.c). `first` ist seine Nummer dort, die Liste traegt die ihres Speichers.
 * Schneiden und Rueckseiten macht der Grafikchip. 0: Dreieck fuer Dreieck abgeben. */
int khdays_g3d_mod_skin(const void *skin, const float *pose, int joints, const float proj[16], const KhdaysG3dMaterial *m,
                        uint32_t attr, uint32_t tex, int32_t replacement, const float uv[4], int translucent_, float ymin,
                        float ymax)
{
    KhSkinLight light;
    float clip[16];
    Polygon *p;
    int number;
    if (g.marker || g.hud || g.viewport[0] != 0 || g.viewport[1] != 0 || g.viewport[2] != 255 || g.viewport[3] != 191) {
        return 0;
    }
    if (!faded(&attr) || (attr >> 16 & 31) == 0 || (attr & 0xc0) == 0) {
        return 1;
    }
    for (int i = 0; i < 4; ++i) { /* zeilenweise: Bildpunkte mal w, die Tiefe vom fernen Ende gemessen */
        const float x = proj[i * 4], y = proj[i * 4 + 1], z = proj[i * 4 + 2], w = proj[i * 4 + 3];
        clip[i] = 4096.0f * 128.0f * (x + w);
        clip[4 + i] = 4096.0f * 96.0f * (w - y);
        clip[8 + i] = 4096.0f * 0.5f * (z - w);
        clip[12 + i] = 4096.0f * w;
    }
    memset(&light, 0, sizeof(light));
    if ((m->attr & 0xf) == 0) {
        for (int c = 0; c < 3; ++c) light.base[c] = (float)m->color[c] * (255.0f / 31.0f);
    } else {
        for (int c = 0; c < 3; ++c) light.base[c] = (float)m->emission[c] * (255.0f / 31.0f);
        for (int i = 0; i < 4; ++i) {
            if (!(m->attr & (1u << i))) continue;
            for (int c = 0; c < 3; ++c) {
                const float lc = (float)g.light_color[i][c] * (255.0f / 31.0f / 32.0f);
                light.base[c] += (float)m->ambient[c] * lc;
                light.diffuse[light.lights][c] = (float)m->diffuse[c] * lc;
                light.specular[light.lights][c] = (float)m->specular[c] * lc;
                light.shine |= m->specular[c] != 0 && g.light_color[i][c] != 0;
                light.dir[light.lights][c] = (float)g.light_vec[i][c] / 4096.0f;
                light.half[light.lights][c] = (float)g.half_vec[i][c] / 4096.0f;
            }
            ++light.lights;
        }
        light.table = g.shininess_on ? g.shininess : NULL;
    }
    if (!khdays_g3d_list_reserve(building, building->npolys + 2, building->nverts)) {
        return 0;
    }
    number = kh_skin_draw(skin, pose, joints, clip, &light, uv, (int)((attr >> 16 & 31) << 3 | (attr >> 18 & 7)));
    if (number < 0) {
        return 0;
    }
    p = &building->polys[building->npolys++];
    memset(p, 0, sizeof(*p));
    p->flags = KHDAYS_G3D_MOD | KHDAYS_G3D_MESH;
    p->attr = attr;
    p->tex = replacement >= 0 ? tex : 0;
    p->replacement = replacement;
    p->first = number;
    p->count = 3;
    p->translucent = translucent_ || translucent(attr, 0);
    p->ymin = ymin;
    p->ymax = ymax;
    if (shade.dark != 0) {
        add_shade(clip, number, tex, replacement, ymax);
    }
    return 1;
}

'''
MOVED = """/* 3DS: nur die Baenke bewegen, die wirklich umziehen; alle zu kopieren kostet Millisekunden, und beim Laden legt das
 * Spiel sie hundertfach um. Liegen zwei Fenster uebereinander, gilt der alte Weg. */
static int moved_only(const u8 *next)
{
    KhdaysBankPlace to[KHDAYS_VRAM_BANKS];
    memcpy(to, place, sizeof(to));
    for (int i = 0; i < KHDAYS_VRAM_BANKS; ++i) {
        if (!khdays_vram_place(i, next[i], &to[i])) {
            return 0;
        }
    }
    for (int i = 0; i < KHDAYS_VRAM_BANKS; ++i) {
        for (int k = 0; k < KHDAYS_VRAM_BANKS; ++k) {
            const u32 a = to[i].cpu, as = khdays_vram_bank_size[i], bs = khdays_vram_bank_size[k];
            const u32 b = to[k].cpu, was = place[k].cpu, mine = place[i].cpu;
            if (i == k) {
                continue;
            }
            if ((a != 0 && b != 0 && a < b + bs && b < a + as) || (mine != 0 && was != 0 && mine < was + bs && was < mine + as)) {
                return 0;
            }
        }
    }
    for (int i = 0; i < KHDAYS_VRAM_BANKS; ++i) {
        if (place[i].cpu != 0 && place[i].cpu != to[i].cpu) {
            memcpy(store + khdays_vram_bank_offset[i], (const void *)KHDAYS_W(place[i].cpu), khdays_vram_bank_size[i]);
        }
    }
    for (int i = 0; i < KHDAYS_VRAM_BANKS; ++i) {
        if (place[i].cpu != 0 && place[i].cpu != to[i].cpu) {
            memset((void *)KHDAYS_W(place[i].cpu), 0, khdays_vram_bank_size[i]);
        }
    }
    for (int i = 0; i < KHDAYS_VRAM_BANKS; ++i) {
        if (to[i].cpu != 0 && place[i].cpu != to[i].cpu) {
            memcpy((void *)KHDAYS_W(to[i].cpu), store + khdays_vram_bank_offset[i], khdays_vram_bank_size[i]);
        }
    }
    memcpy(place, to, sizeof(place));
    memcpy(current, next, sizeof(current));
    rebuild_pages();
    return 1;
}

"""
OWN_SOURCE = """        if (!more_skeleton.empty()) {
            const auto from = read(file.parent_path() / u8(more_skeleton));
            auto source = std::make_shared<kh2::MotionSkeleton>(kh2::read_motion_skeleton(from.data(), from.size()));
            std::vector<int> source_of(own->joints.size(), -1);
            for (const auto &[t, s] : more_bones)
                source_of.at(static_cast<std::size_t>(t)) = s;
            model.kh_more.push_back({more_from, more_to, source, std::make_shared<kh2::Retarget>(*source, *own, source_of, limbs)});
#ifdef KH_STRIKES /* wann je Bewegung die Klinge am schnellsten ist (Bilder zu 1/30 s) */
            for (std::size_t s = more_from; s < more_to && s < motions->slots(); ++s) {
                const kh2::Motion *motion = motions->motion(s);
                if (motion == nullptr)
                    continue;
                kh2::MotionPlayer player(*source);
                std::string text;
                std::array<std::array<float, 3>, 2> last{};
                for (int f = 0; f <= 90; ++f) {
                    player.evaluate(*motion, static_cast<float>(f) * 2.0F, kIdentity, nullptr);
                    int v[2];
                    for (int h = 0; h < 2; ++h) {
                        const Mat &g = player.joints().at(static_cast<std::size_t>((h ? 192 : 100)));
                        const std::array<float, 3> tip{g[12], g[13], g[14]};
                        v[h] = static_cast<int>(std::hypot(tip[0] - last[h][0], tip[1] - last[h][1], tip[2] - last[h][2]));
                        last[h] = tip;
                    }
                    if (f > 0)
                        text += std::to_string(v[0]) + "/" + std::to_string(v[1]) + " ";
                }
                khdays_log("Schlag %zu: %s", s - more_from, text.c_str());
            }
#endif
        }
        if (!own_skeleton.empty()) {
            const auto from = read(file.parent_path() / u8(own_skeleton));
            auto source = std::make_shared<kh2::MotionSkeleton>(kh2::read_motion_skeleton(from.data(), from.size()));
            std::vector<int> source_of(own->joints.size(), -1);
            for (const auto &[t, s] : own_bones)
                source_of.at(static_cast<std::size_t>(t)) = s;
            model.kh_own_source = source;
            model.kh_own_retarget = std::make_shared<kh2::Retarget>(*source, *own, source_of, std::vector<kh2::Retarget::Limb>{});
            for (const WeaponBy &w : weapons_by) {
                const auto g = static_cast<std::size_t>(std::find(model.node_names.begin(), model.node_names.end(), w.node) - model.node_names.begin());
                const kh2::Motion *motion = motions->motion(w.slot);
                if (g >= model.kh2_weapon_turn.size() || motion == nullptr) {
                    say("weapon_by " + w.node + " is ignored");
                    continue;
                }
                kh2::MotionPlayer player(*source);
                player.evaluate(*motion, 0.0F, kIdentity, nullptr);
                const auto frame = [&](int bone) {
                    const Mat m = player.joints().at(static_cast<std::size_t>(bone));
                    Mat r = axes_of(m);
                    r[12] = m[12], r[13] = m[13], r[14] = m[14];
                    return r;
                };
                Mat held = mul(inverse(frame(w.by)), frame(w.bone));
                held[12] *= 0.01F, held[13] *= 0.01F, held[14] *= 0.01F;
                model.kh2_weapon_turn[g] = mul(held, model.kh2_weapon_turn[g]);
                khdays_log("models: %s: %s gehalten %.3f %.3f %.3f m", model.name.c_str(), w.node.c_str(), held[12], held[13], held[14]);
            }
        }
"""

SOFT = """        constexpr float kSoft = 8.0F;
        if (kh_soft_moves != 0 && m.name.find("roxas") != std::string::npos) {
            const bool grip = kh_ledge_fresh();
            bool hurt = (in_air && !grip) || cutting != nullptr;
            for (const Playing &p : playing)
                hurt = hurt || (!grip && p.ratio > 0.0F && m.kh2_air.contains(p.name));
            if (hurt || realtime >= 8.0F) {
                actor.kh_soft_left = 0.0F;
            } else if (game_cut && actor.shown.size() == skin.size()) {
                const Mat shown_back = inverse(actor.kh_shown_root);
                actor.kh_soft.resize(skin.size());
                for (std::size_t j = 0; j < skin.size(); ++j)
                    actor.kh_soft[j] = mul(shown_back, mul(actor.shown[j], m.kh2_rest[j]));
                actor.kh_soft_left = kSoft;
            }
            if (actor.kh_soft_left > 0.0F && actor.kh_soft.size() == skin.size()) {
                actor.kh_soft_left = std::fmax(0.0F, actor.kh_soft_left - realtime);
                const float t = actor.kh_soft_left / kSoft, share = t * t * (3.0F - 2.0F * t);
                if (share > 0.0F) {
                    /* Gelenk fuer Gelenk an seinem Elternteil: Arme und Beine behalten ihre Laenge, das Schwert laeuft im Bogen */
                    static std::vector<Mat> from, to, now;
                    from.resize(skin.size()), to.resize(skin.size()), now.resize(skin.size());
                    const float weight[2] = {share, 1.0F - share};
                    for (std::size_t j = 0; j < skin.size(); ++j) {
                        from[j] = mul(base, actor.kh_soft[j]);
                        to[j] = mul(skin[j], m.kh2_rest[j]);
                        const int up = m.joints[j].parent;
                        if (up >= 0 && static_cast<std::size_t>(up) < j) {
                            const auto u = static_cast<std::size_t>(up);
                            const Mat both[2] = {mul(inverse(from[u]), from[j]), mul(inverse(to[u]), to[j])};
                            now[j] = mul(now[u], khdays::models::blend_frames(both, weight, 2));
                        } else {
                            const Mat both[2] = {from[j], to[j]};
                            now[j] = khdays::models::blend_frames(both, weight, 2);
                        }
                        skin[j] = mul(now[j], m.joints[j].inverse_bind);
                    }
                }
            }
        }
        actor.kh_shown_root = base;
        actor.shown = skin;
        if (Mat lean; kh_soft_moves != 0 && !in_air && m.name.find("roxas") != std::string::npos && kh_lean(base, realtime, in_air, lean))
            for (Mat &s : skin)
                s = mul(lean, s);
"""
# Festhalten an einer Kante: die Kamera folgt dem Weg der Figur (sway.cpp) statt dem Sprung des Spiels
LEDGE = """static Kh2CameraVec kh_ledge_glide(Kh2CameraVec at, Kh2CameraVec last)
{
    extern volatile unsigned kh_ledge_grabbed;
    static unsigned grab;
    static u32 since;
    static Kh2CameraVec from;
    const u32 now = khdays_events_vblank_count();
    if (grab != kh_ledge_grabbed) {
        grab = kh_ledge_grabbed;
        since = now;
        from = last;
    }
    if (grab != 0u && now - since < 20u) {
        const float x = 1.0f - (float)(now - since) / 20.0f, left = x * x * (3.0f - 2.0f * x);
        at.x += (from.x - at.x) * left;
        at.y += (from.y - at.y) * left;
        at.z += (from.z - at.z) * left;
    }
    return at;
}

"""
PATCHES = {
    "runtime/net/net_session.c": [ # source/net3ds.c muss wissen, wann das Spiel sucht; Verbinden ueber Funk dauert laenger
        ("    net.scanning = on != 0;\n", "    net.scanning = on != 0;\n    kh_net_scanning = net.scanning;\n"),
        ("    net.scanning = 0;\n", "    net.scanning = 0;\n    kh_net_scanning = 0;\n"),
        ("static u64 now_ns(void)\n", "extern volatile int kh_net_scanning;\nstatic u64 now_ns(void)\n"),
        ("static const u64 JOIN_SILENT = 5000 * MS;", "static const u64 JOIN_SILENT = 12000 * MS;"),
        ("static unsigned char buffer[65536];", "static unsigned char buffer[17000];"),
        ("typedef unsigned long long u64;\n", ""),
        ('#include <SDL3/SDL.h>\n', ""), ('#include "net_session.h"\n', '#include <SDL3/SDL.h>\n#include "net_session.h"\n'),
    ],
    # nur ein Schritt voraus, nicht Sekunden: ein halbes Megabyte je Kanal waere hier zu viel
    "sound/stream_reader.c": [("#define WINDOW (1u << 18)\n", "#define WINDOW (1u << 12)\n")],
    # Aermel: je 3D-Bild wird nur einer neu an die Hand angepasst, die Feder glaettet dazwischen
    "runtime/mods/cuff_fit.h": [
        ("    HandVec at{}, moving{};\n};\n", "    HandVec at{}, moving{};\n    CuffFit::Target kh_target{}; // 3DS: die letzte Anpassung\n    bool kh_turn = false;\n};\n"),
        # Punkte, die der Schub ohnehin nicht ansieht, vor dem Winkel verwerfen; der Winkel als Naeherung (Fehler unter 0,01 Fach)
        ("    Reading read(const HandVec &p) const\n    {\n", """    static float kh_angle(float b, float a)
    {
        const float x = std::fabs(a), y = std::fabs(b), most = x > y ? x : y;
        if (!(most > 0.0F))
            return 0.0F;
        const float z = (x > y ? y : x) / most, s = z * z;
        float r = ((-0.0464964749F * s + 0.15931422F) * s - 0.327622764F) * s * z + z;
        if (y > x)
            r = 1.57079637F - r;
        if (a < 0.0F)
            r = 3.14159274F - r;
        return b < 0.0F ? -r : r;
    }
    Reading read(const HandVec &p, float before = 1e30F, float inside = 0.0F) const
    {
"""),
        ("        out_of.x = hand_dot(d, axis);\n", "        out_of.x = hand_dot(d, axis);\n        if (!(out_of.x >= from && out_of.x <= to && out_of.x < before))\n            return out_of; // 3DS: `within` bleibt falsch\n"),
        # Punkte, die naeher an der Achse liegen als der Aermel irgendwo, beruehren ihn nie
        ("        out_of.r = std::sqrt(a * a + b * b);\n", "        if (inside > 0.0F && a * a + b * b < inside * inside)\n            return out_of;\n        out_of.r = std::sqrt(a * a + b * b);\n"),
        ("    bool ready = false;\n", "    bool ready = false;\n    float kh_least = 0.0F; // 3DS: die kleinste Weite der Flaeche\n"),
        ("                for (const Triangle &t : triangles)\n                    cast(start, way, t, slot);\n            }\n        }\n", """                for (const Triangle &t : triangles)
                    cast(start, way, t, slot);
            }
        }
        kh_least = 1e30F;
        for (const Slot &slot : slots)
            if (slot.reach > 0.0F)
                kh_least = std::min(kh_least, slot.reach);
"""),
        ("        for (int pass = 0; pass < 3; ++pass)\n            for (const HandVec &p : points) {\n", """        const float inside = kh_least * 0.999F - settings.clearance - std::max(0.0F, settings.own_clearance);
        bool moved = true;
        for (int pass = 0; pass < 3 && moved; ++pass)
            for (const HandVec &p : points) {
                if (&p == points.data())
                    moved = false; // 3DS: hat ein Durchgang nichts verschoben, findet der naechste dasselbe
"""),
        ("                const HandVec d = hand_sub(hand_sub(p, target.shift), center);\n", "                moved = true;\n                const HandVec d = hand_sub(hand_sub(p, target.shift), center);\n"),
        ("            const Reading r = read(hand_sub(p, target.shift));\n            if (r.within", "            const Reading r = read(hand_sub(p, target.shift), 1e30F, inside);\n            if (r.within"),
        ("        Mat o{};\n        for (std::size_t c = 0; c < 4; ++c)\n            for (std::size_t r = 0; r < 4; ++r)\n                for (std::size_t k = 0; k < 4; ++k)\n                    o[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];\n        return o;\n", """        Mat o; // 3DS: die letzte Zeile ist immer 0 0 0 1
        for (std::size_t c = 0; c < 4; ++c) {
            const float x = b[c * 4], y = b[c * 4 + 1], z = b[c * 4 + 2];
            for (std::size_t r = 0; r < 3; ++r)
                o[c * 4 + r] = a[r] * x + a[4 + r] * y + a[8 + r] * z + (c == 3 ? a[12 + r] : 0.0F);
            o[c * 4 + 3] = c == 3 ? 1.0F : 0.0F;
        }
        return o;
"""),
        ("(std::atan2(b, a) + 3.14159265F)", "(kh_angle(b, a) + 3.14159265F)"),
        ("                const Reading r = read(hand_sub(p, target.shift));\n                if (!r.within || r.covered <= 0.25F || r.x >= band_from)\n", "                const Reading r = read(hand_sub(p, target.shift), band_from, inside);\n                if (!r.within || r.covered <= 0.25F)\n"),
    ],
    "runtime/mods/model_hands.cpp": [
        ("        const CuffFit::Target target =\n            cuff_target_mix(cuff.surfaces.empty() ? cuff.fit.fit(points, m.cuff_settings)\n",
         "        motion.kh_turn = fresh ? (c & 1) != 0 : !motion.kh_turn;\n        if (fresh || motion.kh_turn)\n            motion.kh_target =\n            cuff_target_mix(cuff.surfaces.empty() ? cuff.fit.fit(points, m.cuff_settings)\n"
         "                            : &fit_a == &fit_b || between < 0.02F ? fit_a.fit(points, m.cuff_settings)\n"),
        ("                            CuffFit::Target{}, hold);\n", "                            CuffFit::Target{}, hold);\n        const CuffFit::Target &target = motion.kh_target;\n"),
    ],
    # Der 2D-Kern liest das VRAM: vor dem Umlegen der Baenke auf ihn warten. Der Zaehler sagt dem Texturspeicher Bescheid.
    "runtime/core/vram.c": [
        ("static u8 *bank_memory(int bank)\n", "extern void kh_2d_wait(void);\nunsigned khdays_vram_generation;\n\nstatic u8 *bank_memory(int bank)\n"),
        ("    if (!changed) {\n        return;\n    }\n", "    if (!changed) {\n        return;\n    }\n    kh_2d_wait();\n    ++khdays_vram_generation;\n    if (moved_only(next)) {\n        return;\n    }\n"),
        ("void khdays_vram_control_written(void)\n", MOVED + "void khdays_vram_control_written(void)\n"),
    ],
    # Woher die Modelldaten im Speicher stammen: DS-Adressen; Texturspeicher braucht hier niemand.
    "runtime/core/origin.c": [
        ("static u32 key_of(u32 address, u32 *room)\n{\n", "static u32 key_of(u32 address, u32 *room)\n{\n    address = KH_TO_DS(address);\n"),
        ("    if (address >= KHDAYS_HEADERS_BASE && address < 0x03000000u && !khdays_game_heap_ds_memory()) {\n        *room = 0x03000000u - address; /* the headers' heaps, not a mirror */\n        return address;\n    }\n", ""),
        ("    if (address >= 0x06000000u && address < 0x068a4000u) {", "    if (0) {"),
        ('_Static_assert(VRAM_KEYS_END <= KHDAYS_HEAPS_BASE, "the VRAM keys reach the heaps\'");\n', ""),
        ("    if (address >= KHDAYS_HEAPS_BASE && address < KHDAYS_HEAPS_END) { /* above every VRAM key */\n        *room = KHDAYS_HEAPS_END - address;\n        return address;\n    }\n", ""),
        ("    khdays_diag_callers(chain, sizeof(chain), 3);\n", "    chain[0] = 0;\n"),
    ],
    # Auf dem 3DS sieht das Spiel jeden Stapel.
    "runtime/mods/models.cpp": [
        # `weapon … grip x y z`: die Klingen von Days lagen auf dem Handruecken statt in der Faust (KH2s eigene bleiben, wo sie sind)
        ("        holding_bone = {inverse(turn), inverse(m.joints[j].inverse_bind), khdays_events_vblank_count()};\n",
         "        Mat fist = kIdentity;\n        if (const auto grip = m.kh_grip.find(static_cast<int>(g)); grip != m.kh_grip.end()) {\n            const auto by = vec(turn, grip->second);\n            fist[12] = by[0], fist[13] = by[1], fist[14] = by[2];\n        }\n"
         "        holding_bone = {inverse(mul(fist, turn)), inverse(m.joints[j].inverse_bind), khdays_events_vblank_count()};\n"),
        ("            return mul(joint_frame(j), turn);\n", "            return mul(joint_frame(j), mul(fist, turn));\n"),
        ("        const Mat weapon = mul(weapon_pose[b], mul(inverse(m.weapon_rest[b]), turn));\n", "        const Mat weapon = mul(fist, mul(weapon_pose[b], mul(inverse(m.weapon_rest[b]), turn)));\n"),
        # Maentel und Anhaenger (source/sway.cpp)
        ("        khdays::secondary::apply_model_secondary(*m.secondary, in, skin);\n    }\n", "        khdays::secondary::apply_model_secondary(*m.secondary, in, skin);\n    }\n    kh_sway(m, skin);\n"),
        ("    if (static_cast<std::uintptr_t>(reinterpret_cast<const unsigned char *>(&here) - khdays_window) >= 0x100000000ULL) {", "    if (static_cast<void>(here), false) {"),
        # Zeitmessung fuers Protokoll: Pose, Ecken verformen, Dreiecke abgeben
        ("namespace khdays::model_parts {\n\nvoid trace_floor", 'extern "C" unsigned long long svcGetSystemTick(void);\nextern "C" { unsigned long long kh_model_ticks[5]; }\n\nnamespace khdays::model_parts {\n\nvoid kh_sway(const Model &m, std::vector<Mat> &skin);\nvoid kh_upright(const float *proj, const Mat &root, float out[16]);\nvoid trace_floor'),
        ("    const uint32_t tex = (7u << 26)", "    float ymin, ymax;\n    const bool seen = in_view(m, proj, ymin, ymax);\n    kh_model_ticks[0] += svcGetSystemTick() - kh_draw_began;\n    if (!seen) {\n        ++kh_model_ticks[4];\n        khdays_g3d_set_clip_owner(0);\n        return;\n    }\n    const uint32_t tex = (7u << 26)"),
        ("        clip.resize(mesh.vertices.size());\n", "        const auto began = svcGetSystemTick();\n        if (skinned(mesh, attr, tex, picture, offset, unskinned, proj.data(), ymin, ymax)) {\n            kh_model_ticks[2] += svcGetSystemTick() - began;\n            continue;\n        }\n        clip.resize(mesh.vertices.size());\n"),
        ("        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {\n            const KhdaysG3dClipVertex tri[3]", "        const auto bent = svcGetSystemTick();\n        kh_model_ticks[1] += bent - began;\n        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {\n            const KhdaysG3dClipVertex tri[3]"),
        ('extern "C" void khdays_models_draw_begin(const void *resource, const void *render_obj)\n{\n', ROOM + 'extern "C" void khdays_models_draw_begin(const void *resource, const void *render_obj)\n{\n'),
        ("    if (it == models.end()) {\n        char name[160], relative[200]", "    if (it == models.end()) {\n        const u32 kh_now = khdays_events_vblank_count();\n        if (const auto w = later.find(key); w != later.end() && static_cast<s32>(w->second - kh_now) > 0)\n            return;\n        if (!make_room(kh_now))\n            return;\n        char name[160], relative[200]"),
        ("        std::unique_ptr<Model> loaded;\n        const bool named = khdays_names_model(file, offset, name, sizeof(name)) != 0;\n", "        std::unique_ptr<Model> loaded;\n        const bool named = khdays_names_model(file, offset, name, sizeof(name)) != 0;\n        try {\n"),
        ("        it = models.emplace(key, std::move(loaded)).first;\n", "        } catch (const std::bad_alloc &) {\n            kh_log(\"KH2-Modelle: fuer %s fehlt Speicher, bald noch einmal\", key);\n            later[key] = kh_now + 90U;\n            make_room(kh_now, true);\n            return;\n        }\n        later.erase(key);\n        it = models.emplace(key, std::move(loaded)).first;\n"),
        ("    model_start = static_cast<const unsigned char *>(resource);\n    if (active != nullptr && active->own) {", "    if (active != nullptr && too_many(*active, khdays_events_vblank_count()))\n        active = nullptr;\n    model_start = static_cast<const unsigned char *>(resource);\n    if (active != nullptr && active->own) {"),
        ("void draw(Model &m)\n{\n", WHOLE + SHADE + SEAT + AGAIN + "void draw(Model &m)\n{\n    const auto kh_draw_began = svcGetSystemTick();\n"),
        ("        play_kh2(m, scaled_root);\n", "        {\n            const auto began = svcGetSystemTick();\n            play_kh2(m, scaled_root);\n            kh_model_ticks[3] += svcGetSystemTick() - began;\n        }\n        if (const auto still = m.ds_turns.find(\"\"); still != m.ds_turns.end()) {\n            // Kapuze und Kordeln haengen fest (tools/kh2_pack.py), auch wenn eine KH2-Bewegung spielt\n            for (const auto &[j, turn] : still->second) {\n                if ((j != 101 && j != 103 && j != 220) || m.joints.size() != 308 || m.joints[j].parent < 0)\n                    continue;\n                const Mat &bind = m.joints[j].bind;\n                skin[j] = mul(skin[static_cast<std::size_t>(m.joints[j].parent)], mul(inverse(bind), mul(turn, bind)));\n                for (std::size_t k = j + 1; k < j + 4 && m.joints[k].parent == static_cast<int>(k) - 1; ++k)\n                    skin[k] = skin[j];\n            }\n        }\n"),
        ("mesh.vertex_alpha == VertexAlpha::blended, mesh.sky);\n        }\n    }\n", "mesh.vertex_alpha == VertexAlpha::blended, mesh.sky);\n        }\n        kh_model_ticks[2] += svcGetSystemTick() - bent;\n    }\n    ++kh_model_ticks[4];\n"),
        ("    const Mat scaled_root = mul(root, scale);\n", "    const Mat scaled_root = mul(root, scale);\n    kh_count();\n    if (!kh_again(m, scaled_root, proj)) {\n"),
        ("    const Mat unskinned = scaled_root;", "    kh_keep(m, scaled_root);\n    }\n    const Mat unskinned = scaled_root;"),
        # die Ruhelage je Gelenk liegt schon umgekehrt bereit
        ("        const auto rest = [&](std::size_t j) { return inverse(m.joints[j].inverse_bind); };\n",
         "        const bool ready = m.kh2_rest.size() == m.joints.size();\n        const auto rest = [&](std::size_t j) { return ready ? m.kh2_rest[j] : inverse(m.joints[j].inverse_bind); };\n"),
        ("        return mul(mul(skin[j], inverse(m.joints[j].inverse_bind)), unscale);", "        return mul(mul(skin[j], m.kh2_rest.size() == m.joints.size() ? m.kh2_rest[j] : inverse(m.joints[j].inverse_bind)), unscale);"),
        # Bodenschatten: das fertige Netz noch einmal, vom Grafikchip auf den Boden gelegt
        ("    const uint32_t game_alpha = (material.attr >> 16) & 31u;\n    for (const Mesh &mesh : m.meshes) {\n",
         "    const uint32_t game_alpha = (material.attr >> 16) & 31u;\n    kh_shade(scaled_root);\n    const bool seated = kh_seated(m, scaled_root);\n    for (const Mesh &mesh : m.meshes) {\n"
         "        if (mesh.kh_seat != 0 && (mesh.kh_seat > 0) != seated)\n            continue;\n"),
        ("    ++kh_model_ticks[4];\n    khdays_g3d_set_clip_owner(0);\n}\n\n// Whether `path`", "    khdays_g3d_mod_shade(nullptr, nullptr, nullptr, 0);\n    ++kh_model_ticks[4];\n    khdays_g3d_set_clip_owner(0);\n}\n\n// Whether `path`"),
        # die Haltung aus Days: aufgeschoben, solange eine Bewegung aus KH2 sie ganz ersetzen kann
        ("void draw(Model &m)\n{\n", """static void (*kh_days_run)(void *);
static void *kh_days_of;
void kh_days_now()
{
    if (kh_days_run != nullptr) {
        const auto run = kh_days_run;
        kh_days_run = nullptr;
        run(kh_days_of);
    }
}

void draw(Model &m)
{
"""),
        ("    std::vector<const Mat *> ds_turn(m.joints.size(), nullptr);\n", "    skin.resize(m.joints.size());\n    auto kh_days = [&]() {\n    std::vector<const Mat *> ds_turn(m.joints.size(), nullptr);\n"),
        ("        skin[j] = w != nullptr ? mul(scaled_root, mul(*w, joint.inverse_bind)) : mul(joint_place[j], joint.bind);\n    }\n", """        skin[j] = w != nullptr ? mul(scaled_root, mul(*w, joint.inverse_bind)) : mul(joint_place[j], joint.bind);
    }
    };
    kh_days_run = nullptr;
    if (m.kh2_motions && !m.kh2_sections.empty() && m.hands.empty() && m.held_name.empty() && trace == 0) {
        kh_days_of = &kh_days;
        kh_days_run = [](void *of) { (*static_cast<decltype(kh_days) *>(of))(); };
    } else {
        kh_days();
    }
"""),
        ("            play_kh2(m, scaled_root);\n            kh_model_ticks[3]", "            play_kh2(m, scaled_root);\n            kh_days_run = nullptr;\n            kh_model_ticks[3]"),
    ],
    # Jede Dreiecksecke kommt einzeln aus der Datei: gleiche zusammenlegen, sonst wird jede dreimal verformt.
    "runtime/core/arm7.c": [
        # Speicherpunkt (source/savepoint.c): schreibt wie der Befehl 8 des Spiels in den Sicherungsspeicher
        ("static int backup_range(u32 offset, u32 length)\n{\n    return backup != NULL && offset <= backup_size && length <= backup_size - offset;\n}\n",
         "static int backup_range(u32 offset, u32 length)\n{\n    return backup != NULL && offset <= backup_size && length <= backup_size - offset;\n}\n\n"
         "int kh_backup_write(u32 to, const void *from, u32 size)\n{\n    if (!backup_range(to, size))\n        return 0;\n    memcpy(backup + to, from, size);\n"
         "    backup_changed = 1;\n    backup_extent = to + size > backup_extent ? to + size : backup_extent;\n    return 1;\n}\n"),
    ],
    # `align <Gelenk> turn x y z Groesse dx dy dz`: ein Gegenstand (Demyx' Sitar) in Ruhe fest gedreht, vergroessert und versetzt (Meter)
    "runtime/mods/model_bones.cpp": [
        ("                bones.aligns[b] = kind;\n            } else {\n", "                bones.aligns[b] = kind;\n            } else if (std::string rest; kind == \"turn\" && std::getline(words, rest)) {\n"
         "                bones.aligns[b] = \"turn \" + rest;\n            } else {\n"),
    ],
    "runtime/mods/model_load.cpp": [
        ("            const Mat r = align_part(al->second == \"foot\", own, its, degrees);\n",
         "#ifdef KH_ALIGN_DUMP\n            for (const auto *c : {&own, &its})\n                for (const auto &p : *c)\n                    if (al->second[0] == 't')\n"
         "                    khdays_log(\"Wolke %s %s %.4f %.4f %.4f\", joint.name.c_str(), c == &own ? \"KH2\" : \"Days\", static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2]));\n            if (al->second[0] == 't')\n                for (const auto &mesh : game.meshes)\n                    for (const auto &v : mesh.vertices) {\n                        const std::uint32_t pal = v.joints[0];\n                        if (pal >= game.palette.size()) continue;\n                        Mat pm;\n                        std::copy(game.palette[pal].begin(), game.palette[pal].end(), pm.begin());\n                        const auto at = point(pm, v.position);\n                        khdays_log(\"Alle %u %d %.3f %.3f %.3f\", pal, pal < game.palette_bones.size() && !game.palette_bones[pal].empty() ? (int)game.palette_bones[pal].front().first : -1, (double)(at[0]), (double)(at[1]), (double)(at[2]));\n                    }\n#endif\n"
         "            const Mat r = al->second[0] == 't' ? fixed_turn(al->second, degrees) : align_part(al->second == \"foot\", own, its, degrees);\n"),
        ("// Corrects each joint's rest pose to its node's,", "Mat fixed_turn(const std::string &line, float &degrees)\n{\n    std::array<float, 7> a{0, 0, 0, 1};\n"
         "    std::sscanf(line.c_str(), \"turn %f %f %f %f %f %f %f\", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6]);\n    Mat r = kIdentity;\n    for (std::size_t i = 0; i < 3; ++i) {\n"
         "        const float c = std::cos(a[i] * 0.01745329F), s = std::sin(a[i] * 0.01745329F);\n        const std::size_t u = (i + 1) % 3, v = (i + 2) % 3;\n"
         "        Mat t = kIdentity;\n        t[u * 4 + u] = c, t[u * 4 + v] = s, t[v * 4 + u] = -s, t[v * 4 + v] = c;\n        r = mul(t, r);\n    }\n"
         "    for (std::size_t i = 0; i < 12; ++i)\n        r[i] *= a[3];\n    for (std::size_t i = 0; i < 3; ++i)\n        r[12 + i] = a[4 + i];\n    degrees = std::fabs(a[0]) + std::fabs(a[1]) + std::fabs(a[2]);\n    return r;\n}\n\n// Corrects each joint's rest pose to its node's,"),
        # `hide`: im Sitzen fuehrt der Mantel nicht mehr ueber die Beine. Das Ausgeblendete bleibt als eigenes Netz (kh_seat)
        ("            std::vector<std::uint32_t> kept, fading;\n", "            std::vector<std::uint32_t> kept, fading, seat;\n"),
        ("                    ++dropped;\n                    continue;\n                }\n                to.insert(",
         "                    ++dropped;\n                    seat.insert(seat.end(), mesh.indices.begin() + static_cast<std::ptrdiff_t>(t),\n"
         "                                mesh.indices.begin() + static_cast<std::ptrdiff_t>(t + 3));\n                    continue;\n                }\n"
         "                if (&to == &fading)\n                    seat.insert(seat.end(), mesh.indices.begin() + static_cast<std::ptrdiff_t>(t),\n"
         "                                mesh.indices.begin() + static_cast<std::ptrdiff_t>(t + 3));\n                to.insert("),
        ("            if (!fading.empty()) {\n                Mesh f = mesh;", "            if (!seat.empty() && h.joints.size() == 5U) {\n                Mesh s = mesh;\n                s.indices = std::move(seat);\n"
         "                s.kh_seat = 1;\n                weld(s);\n                faded_meshes.push_back(std::move(s));\n                for (std::size_t k = 0; k < 4; ++k)\n"
         "                    model->kh_legs[k] = joint_named(*model, h.joints[k + 1]);\n            }\n            if (!fading.empty()) {\n                Mesh f = mesh;"),
        ("                f.translucent = true;\n                faded +=", "                f.translucent = true;\n                f.kh_seat = -1;\n                faded +="),
        ("    for (const auto &[texture, why] : mod.missing_textures) {\n", "    for (const auto &[texture, why] : mod.missing_textures)\n        if (why.find(\"bad_alloc\") != std::string::npos)\n            throw std::bad_alloc(); // lieber spaeter noch einmal als weiss\n    for (const auto &[texture, why] : mod.missing_textures) {\n"),
        ("            if (f.replacement < 0)\n                return nullptr;\n", "            if (kh_mods_short())\n                throw std::bad_alloc();\n            if (f.replacement < 0)\n                return nullptr;\n"),
        ("                khdays_textures_add((name + \"/\" + key + tag).c_str(), texture.width, texture.height, pixels);\n", "                khdays_textures_add((name + \"/\" + key + tag).c_str(), texture.width, texture.height, pixels);\n            if (kh_mods_short())\n                throw std::bad_alloc();\n"),
        ("    Loading loading{name, path};\n", "    struct Whole { // bricht das Laden ab, bleiben keine Netze liegen\n        Model *m;\n        ~Whole()\n        {\n            if (m != nullptr)\n                for (const Mesh &mesh : m->meshes)\n                    kh_skin_free(mesh.kh_skin);\n        }\n    } whole{model.get()};\n    Loading loading{name, path};\n"),
        ("    load_kh2_motions(*model, path);\n    return model;\n", "    load_kh2_motions(*model, path);\n    whole.m = nullptr;\n    return model;\n"),
        ("namespace khdays::model_parts {\n", "#include \"../../../../source/skin.h\"\nextern \"C\" int kh_mods_short(void); // source/mods.c\n\nnamespace khdays::model_parts {\n"),
        ("    } catch (const std::exception &e) {\n        std::fprintf(stderr, \"models: %s cannot be read", "    } catch (const std::bad_alloc &) {\n        throw;\n    } catch (const std::exception &e) {\n        std::fprintf(stderr, \"models: %s cannot be read"),
("                faded_meshes.push_back(std::move(f));\n", "                weld(f); // die uebrigen behalten ihre verdeckten Ecken: hand_body liest sie\n                faded_meshes.push_back(std::move(f));\n"),
        ("        out.double_sided = model->cull == 1", "        weld(out);\n        out.double_sided = model->cull == 1"),
    ],
    # stand sonst bei jedem Bild im Protokoll auf der SD-Karte
    "runtime/camera/kh2_camera_hooks.c": [
        ("    if (want != last_want || flags != last_flags || cam[WORD_MODE] != last_mode) {\n", "    if (0) {\n"),
        ("    in->player = read_vec(KHDAYS_W(player));\n", "    in->player = kh_ledge_glide(read_vec(KHDAYS_W(player)), s.last_player);\n"),
        ("static int same_place(Kh2CameraVec player)\n", LEDGE + "static int same_place(Kh2CameraVec player)\n"),
    ],
    # Zeichen fuer Zeichen von der SD-Karte zu lesen dauert Sekunden
    "runtime/mods/model_kh2_motions.cpp": [
        ("words >> by[0] >> by[1] >> by[2]))) {\n                say(\"\\\"\" + line +\n                    \"\\\": write `weapon", "words >> by[0] >> by[1] >> by[2])) ||\n                (words >> r && !(r == \"grip\" && words >> weapon_grip[b][0] >> weapon_grip[b][1] >> weapon_grip[b][2]))) {\n                say(\"\\\"\" + line +\n                    \"\\\": write `weapon"),
        ("    std::map<std::string, std::array<float, 3>> weapon_degrees;", "    std::map<std::string, std::array<float, 3>> weapon_grip; // 3DS: die Mitte der Faust im Rahmen der Waffe (Meter)\n    std::map<std::string, std::array<float, 3>> weapon_degrees;"),
        ("= turn_of(weapon_degrees[node]);\n", "= turn_of(weapon_degrees[node]);\n        if (const auto grip = weapon_grip.find(node); grip != weapon_grip.end())\n            model.kh_grip[static_cast<int>(g - model.node_names.begin())] = grip->second;\n"),
        # Roxas mit zwei Schwertern in seinem normalen Modell: die Bewegungen eines `own`-Satzes stammen von einem anderen
        # Modell (`own_skeleton`, `own_bone`); `weapon_by <Gelenk> <Knochen> <Halter> at <Slot>` haelt das Schwert wie dort
        ("    return own_slot(m, slot) ? *m.kh2_own_skeleton : *m.kh2_skeleton;\n",
         "    if (const auto *more = kh_more_of(m, slot))\n        return *more->source;\n    return own_slot(m, slot) ? (m.kh_own_source ? *m.kh_own_source : *m.kh2_own_skeleton) : *m.kh2_skeleton;\n"),
        ("    if (own_slot(m, slot))\n        out = played;\n", "    if (const auto *more = kh_more_of(m, slot))\n        more->retarget->apply(played, out);\n    else if (own_slot(m, slot) && m.kh_own_retarget)\n        m.kh_own_retarget->apply(played, out);\n    else if (own_slot(m, slot))\n        out = played;\n"),
        # `more_skeleton <mdlx> <von> <bis>` und `more_bone <Knochen> <dortiger>`: Bewegungen eines dritten Modells
        ("// The skeleton a slot's motion plays on, and its pose", "static const Model::KhMore *kh_more_of(const Model &m, std::size_t slot)\n{\n    for (const auto &x : m.kh_more)\n"
         "        if (slot >= x.from && slot < x.to)\n            return &x;\n    return nullptr;\n}\n\n// The skeleton a slot's motion plays on, and its pose"),
        ("    std::string skeleton;                   // the mdlx", "    std::string more_skeleton;\n    std::size_t more_from = 0, more_to = 0;\n    std::vector<std::pair<int, int>> more_bones;\n    std::string own_skeleton;\n    std::vector<std::pair<int, int>> own_bones;\n    struct WeaponBy { std::string node; int bone, by; std::size_t slot; };\n    std::vector<WeaponBy> weapons_by;\n    std::string skeleton;                   // the mdlx"),
        ("        } else if (a == \"skeleton\") {\n", "        } else if (a == \"own_skeleton\") {\n            own_skeleton = b;\n        } else if (a == \"more_skeleton\") {\n            more_skeleton = b;\n            words >> more_from >> more_to;\n        } else if (a == \"more_bone\") {\n            std::string c;\n            int t0 = 0, t1 = 0, s0 = 0, s1 = 0;\n"
         "            if ((words >> c) && span(b, t0, t1) && span(c, s0, s1) && t1 - t0 == s1 - s0)\n                for (int i = 0; i <= t1 - t0; ++i)\n                    more_bones.emplace_back(t0 + i, s0 + i);\n"
         "            else\n                say(\"\\\"\" + line + \"\\\" is ignored\");\n        } else if (a == \"weapon_by\") {\n            WeaponBy w{b, 0, 0, 0};\n            std::string at;\n"
         "            if (words >> w.bone >> w.by >> at >> w.slot)\n                weapons_by.push_back(w);\n        } else if (a == \"own_bone\") {\n            std::string c;\n            int t0 = 0, t1 = 0, s0 = 0, s1 = 0;\n"
         "            if ((words >> c) && span(b, t0, t1) && span(c, s0, s1) && t1 - t0 == s1 - s0)\n                for (int i = 0; i <= t1 - t0; ++i)\n                    own_bones.emplace_back(t0 + i, s0 + i);\n"
         "            else\n                say(\"\\\"\" + line + \"\\\" is ignored\");\n        } else if (a == \"skeleton\") {\n"),
        ("        if (skeleton.empty()) {\n            model.kh2_skeleton = own;\n", OWN_SOURCE + "        if (skeleton.empty()) {\n            model.kh2_skeleton = own;\n"),
        ("        model.kh2_own_slots.clear();\n        auto motions", "        model.kh2_own_slots.clear();\n        model.kh_own_source.reset();\n        model.kh_own_retarget.reset();\n        model.kh_more.clear();\n        auto motions"),
        # Spielt genau eine Bewegung, gibt es nichts zu mischen
        ("    std::vector<Mat> frames;\n    std::vector<float> weights;\n    for (std::size_t j = 0; j < count; ++j) {\n",
         "    if (poses.size() == 1 && !(game > 0.0F)) {\n        const auto &only = placed.front();\n        for (std::size_t j = 0; j < count; ++j)\n"
         "            if (const int bone = m.kh2_bone[j]; bone >= 0 && static_cast<std::size_t>(bone) < only.size())\n"
         "                skin[j] = mul(only[static_cast<std::size_t>(bone)], m.joints[j].inverse_bind);\n        into_idle();\n        return;\n    }\n"
         "    std::vector<Mat> frames;\n    std::vector<float> weights;\n    for (std::size_t j = 0; j < count; ++j) {\n"),
        # die zuletzt gezeigte Haltung erst umrechnen, wenn sie gebraucht wird
        ("            actor.held = actor.shown;\n", "            const Mat shown_back = inverse(actor.kh_shown_root);\n            actor.held.resize(skin.size());\n"
         "            for (std::size_t j = 0; j < skin.size(); ++j)\n                actor.held[j] = mul(shown_back, mul(actor.shown[j], m.kh2_rest[j]));\n"),
        ("        const Mat from_root = inverse(base);\n        actor.shown.resize(skin.size());\n        for (std::size_t j = 0; j < skin.size(); ++j)\n"
         "            actor.shown[j] = mul(from_root, mul(skin[j], m.kh2_rest[j]));\n", "        actor.kh_shown_root = base;\n        actor.shown = skin;\n"),
        # Roxas: wo das Spiel hart umschneidet (Schlag auf Schlag, Absprung, Rolle), 6 VBlanks ueberblenden; Treffer bleiben hart
        ("        actor.kh_shown_root = base;\n        actor.shown = skin;\n", SOFT),
        # Spielt keine KH2-Bewegung, wird ihre Datei (bis 1 MB) auch nicht gebraucht: Figuren der Szenen laden schneller
        ("    if (mset.empty()) {\n", "    const bool plays_kh2 = !sections.empty() || !model.kh2_air.empty() || !extras.empty() || !weapon_mset.empty() ||\n                           std::any_of(ds_rules.begin(), ds_rules.end(), [](const DsPoseRule &r) { return r.slot >= 0; });\n    if (mset.empty() || !plays_kh2) {\n"),
        ("            std::ifstream f(p, std::ios::binary);\n            if (!f) {", "            std::vector<std::uint8_t> whole;\n            if (!kh_read_whole(p.string().c_str(), whole)) {"),
        ("            return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};\n", "            return whole;\n"),
        ("namespace khdays::model_parts {\n", '#include "../../../../source/read_whole.h"\nextern "C" int kh_soft_moves;\n\nnamespace khdays::model_parts {\nbool kh_lean(const Mat &base, float realtime, bool air, Mat &out); /* sway.cpp */\nbool kh_ledge_fresh();\n'),
        ("""    std::vector<std::vector<Mat>> placed;
    for (const Pose &pose : poses) {
        std::vector<Mat> joints;
        for (const auto &g : *pose.joints) {
            Mat w = mul(pose.turn, mul(pose.taken, g));
            w[12] = (w[12] + pose.offset[0]) * 0.01F;
            w[13] = (w[13] + pose.offset[1]) * 0.01F;
            w[14] = (w[14] + pose.offset[2]) * 0.01F;
            joints.push_back(mul(base, w));
        }
        placed.push_back(std::move(joints));
    }
""", """    /* 3DS: Drehung, Versatz und Massstab sind fuer alle Knochen gleich und stehen in einer Matrix davor; der Speicher bleibt */
    static std::vector<std::vector<Mat>> placed, undone;
    static std::vector<std::vector<char>> has_undone;
    if (placed.size() < poses.size()) {
        placed.resize(poses.size());
        undone.resize(poses.size());
        has_undone.resize(poses.size());
    }
    for (std::size_t i = 0; i < poses.size(); ++i) {
        const Pose &pose = poses[i];
        Mat before = mul(pose.turn, pose.taken);
        before[12] = (before[12] + pose.offset[0]) * 0.01F;
        before[13] = (before[13] + pose.offset[1]) * 0.01F;
        before[14] = (before[14] + pose.offset[2]) * 0.01F;
        before = mul(base, before);
        const std::size_t n = pose.joints->size();
        placed[i].resize(n);
        undone[i].resize(n);
        has_undone[i].assign(n, 0);
        for (std::size_t b = 0; b < n; ++b) {
            Mat w = (*pose.joints)[b];
            w[12] *= 0.01F;
            w[13] *= 0.01F;
            w[14] *= 0.01F;
            placed[i][b] = mul(before, w);
        }
    }
"""),
        ("    std::vector<Mat> game_frame(count), mixed(count);\n    std::vector<char> is_mixed(count, 0);\n    for (std::size_t j = 0; j < count; ++j)\n",
         "    static std::vector<Mat> game_frame, mixed;\n    static std::vector<char> is_mixed;\n    game_frame.resize(count);\n    mixed.resize(count);\n    is_mixed.assign(count, 0);\n    for (std::size_t j = 0; game > 0.0F && j < count; ++j)\n"),
        ("""    std::vector<Mat> frames;
    std::vector<float> weights;
    for (std::size_t j = 0; j < count; ++j) {
        const int bone""", """    static std::vector<Mat> frames;
    static std::vector<float> weights;
    for (std::size_t j = 0; j < count; ++j) {
        const int bone"""),
        ("""        frames.assign(1, on_parent ? mul(inverse(game_frame[static_cast<std::size_t>(parent)]), game_frame[j])
                                   : game_frame[j]);
        weights.assign(1, game / total);
""", """        frames.clear();
        weights.clear();
        if (game > 0.0F) {
            frames.push_back(on_parent ? mul(inverse(game_frame[static_cast<std::size_t>(parent)]), game_frame[j])
                                       : game_frame[j]);
            weights.push_back(game / total);
        }
"""),
        ("            frames.push_back(on_parent ? mul(inverse(placed[p][pb]), placed[p][b]) : placed[p][b]);\n", """            if (on_parent && !has_undone[p][pb]) { /* 3DS: einmal je Elternteil */
                has_undone[p][pb] = 1;
                undone[p][pb] = inverse(placed[p][pb]);
            }
            frames.push_back(on_parent ? mul(undone[p][pb], placed[p][b]) : placed[p][b]);
"""),
        # die Haltung aus Days erst rechnen, wenn etwas sie braucht (models.cpp: kh_days_wait)
        ("bool kh_ledge_fresh();\n", "bool kh_ledge_fresh();\nvoid kh_days_now();\n"),
        ("    if (poses.empty()) {\n        into_idle();\n", "    if (poses.empty()) {\n        kh_days_now();\n        into_idle();\n"),
        ("        if (trace_kh2 && enters) {\n", "        if (trace_kh2 && enters) {\n            kh_days_now();\n"),
        ("    static std::vector<Mat> game_frame, mixed;\n", """    {
        bool days = game > 0.0F;
        std::size_t least = static_cast<std::size_t>(-1);
        for (std::size_t i = 0; i < poses.size(); ++i)
            least = std::min(least, placed[i].size());
        days = days || count < skin.size();
        for (std::size_t j = 0; !days && j < count; ++j)
            days = m.kh2_bone[j] < 0 || static_cast<std::size_t>(m.kh2_bone[j]) >= least;
        if (days)
            kh_days_now();
    }
    static std::vector<Mat> game_frame, mixed;
"""),
    ],
    # Die Flaechen vor dem Beschnitt braucht nur der PC (Zwischenbilder); KH2-Dreiecke liegen fast immer ganz im Bild.
    "gfx/g3d_geometry.c": [
        ("typedef KhdaysG3dList List;\n", '#include "../../../source/skin.h"\ntypedef KhdaysG3dList List;\nstatic uint32_t list_serial;\n'),
        ("static void clear_list(List *l)\n{\n", "static void clear_list(List *l)\n{\n    static int round;\n    l->skins = round = (round + 1) % KH_SKIN_LISTS;\n    kh_skin_list(round);\n    l->serial = ++list_serial;\n"),
        ("void khdays_g3d_clip_polygon(const KhdaysG3dClipVertex *v)\n{", MESH + "void khdays_g3d_clip_polygon(const KhdaysG3dClipVertex *v)\n{"),
        ("    KhdaysG3dPreInfo *info;\n    if (!pre_reserve(building", "    KhdaysG3dPreInfo *info;\n    if (1) {\n        memcpy(spare->viewport, g.viewport, 4);\n        spare->widen = g.widen;\n        return spare;\n    }\n    if (!pre_reserve(building"),
        ("    const double det = (double)v[0].x * ((double)v[1].y * v[2].w - (double)v[2].y * v[1].w) -\n                       (double)v[1].x * ((double)v[0].y * v[2].w - (double)v[2].y * v[0].w) +\n                       (double)v[2].x * ((double)v[0].y * v[1].w - (double)v[1].y * v[0].w);\n    const int front = det > 0;\n    if (n < 3 || n > 4) {",
         "    const float det = v[0].x * (v[1].y * v[2].w - v[2].y * v[1].w) - v[1].x * (v[0].y * v[2].w - v[2].y * v[0].w) +\n                      v[2].x * (v[0].y * v[1].w - v[1].y * v[0].w);\n    const int front = det > 0;\n    int inside = 1;\n    if (n < 3 || n > 4) {"),
        ("    memcpy(a, v, sizeof(*v) * n);\n    for (int axis = 0; axis < 3 && count > 0; ++axis) {\n        /* Sequence HUD", "    memcpy(a, v, sizeof(*v) * n);\n    for (int i = 0; i < n; ++i) {\n        const float w = v[i].w, side = w * widen;\n        inside &= v[i].x <= side && v[i].x >= -side && v[i].y <= w && v[i].y >= -w && v[i].z >= -w;\n    }\n    for (int axis = 0; !inside && axis < 3 && count > 0; ++axis) {\n        /* Sequence HUD"),
    ],
    "hal/sdk_mi.c": [("(u32)dest == 0x04000400u", "KH_TO_DS(dest) == 0x04000400u")],
    "hal/sdk_os.c": [("return 0x027e0000;", "return KH_DS(0x027e0000);")],
    "runtime/core/io_regs.c": [
        ('    for (u32 i = 0; i < count; ++i) {\n        dma_unit(dma[channel].source',
         '    if (dma_fast(channel, count, size, dst_mode, src_mode)) {\n        count = 0;\n    }\n    for (u32 i = 0; i < count; ++i) {\n        dma_unit(dma[channel].source'),
        ('/* One burst: the CNT word count of units. */',
         '/* 3DS: ganze Transfers am Stueck, wo keine Register mitspielen: Befehlslisten an die Geometrie, Speicher nach Speicher. */\nextern unsigned long long svcGetSystemTick(void);\nu64 kh_geometry_ticks;\nu32 kh_geometry_words;\n\nextern void khdays_ui_text_memory_copy(const void *source, void *destination, unsigned int size, unsigned int owner);\nstatic int dma_fast(int channel, u32 count, int size, u32 dst_mode, u32 src_mode)\n{\n    const u32 bytes = count * (u32)size, span = bytes - (u32)size;\n    const u32 from = dma[channel].source & ~(u32)(size - 1), to = dma[channel].destination & ~(u32)(size - 1);\n    const u32 s = dma_bus(from), d = dma_bus(to);\n    const u8 *src;\n    u8 *dst;\n    if (s == 0 || d == 0 || src_mode != 0 || dma_bus(from + span) - s != span || (s >> 24) != ((s + span) >> 24) ||\n        is_io_address(s) || is_io_address(s + span)) {\n        return 0;\n    }\n    src = KHDAYS_W(s);\n    if (dst_mode == 2 && size == 4 && d >= 0x04000400u && d < 0x04000440u) {\n        const u64 began = svcGetSystemTick();\n        IO32(d - KHDAYS_IO_BASE) = ((const u32 *)src)[count - 1];\n        khdays_g3d_words((const uint32_t *)src, count);\n        kh_geometry_ticks += svcGetSystemTick() - began;\n        kh_geometry_words += count;\n        dma[channel].source += bytes;\n        return 1;\n    }\n    if ((dst_mode != 0 && dst_mode != 3) || dma_bus(to + span) - d != span || (d >> 24) != ((d + span) >> 24) ||\n        is_io_address(d) || is_io_address(d + span)) {\n        return 0;\n    }\n    dst = KHDAYS_W(d);\n    if (src < dst + bytes && dst < src + bytes) {\n        return 0; /* ueberlappend: Einheit fuer Einheit wie das DS */\n    }\n    memcpy(dst, src, bytes);\n    khdays_ui_text_memory_copy(src, dst, bytes, 0); /* source/hdtext.c */\n    dma[channel].source += bytes;\n    dma[channel].destination += bytes;\n    return 1;\n}\n\n/* One burst: the CNT word count of units. */'),
        ('    offset = address - KHDAYS_IO_BASE;\n    if (khdays_timing_on() && overlaps(offset, size, 0x100, 16)) {\n        khdays_timing_access(KHDAYS_TIMING_TIMER_WRITE',
         '    offset = address - KHDAYS_IO_BASE;\n    if (size == 4 && (offset & 3) == 0 && offset >= 0x440 && offset < 0x600) { /* 3DS: der haeufigste Fall zuerst */\n        khdays_g3d_port(offset, IO32(offset));\n        return;\n    }\n    if (khdays_timing_on() && overlaps(offset, size, 0x100, 16)) {\n        khdays_timing_access(KHDAYS_TIMING_TIMER_WRITE'),
        ("static int is_io_address(u32 address)\n{\n", "static int is_io_address(u32 address)\n{\n    address = KH_TO_DS(address);\n"),
        ("static u8 *host_address(u32 address)\n{\n", "static u8 *host_address(u32 address)\n{\n    address = KH_TO_DS(address);\n"),
        ("    u32 value = 0;\n    khdays_io_caller", "    u32 value = 0;\n    address = KH_TO_DS(address);\n    khdays_io_caller"),
        ("    u8 before[4];\n    u8 *host = host_address(address);\n", "    u8 before[4];\n    u8 *host;\n    address = KH_TO_DS(address);\n    host = host_address(address);\n"),
        ("    if (address < 0x02000000u) {\n        return 0;", "    address = KH_TO_DS(address);\n    if (address < 0x100000u || (address >= 0x01ff8000u && address < 0x02000000u)) {\n        return 0;"),
        # Das DTCM traegt hier echte Daten; der Spiegel darunter ist kein Speicher des 3DS.
        ("        return address - 0x00400000u;\n", "        return address;\n"),
    ],
}


def put(target: Path, text: str):
    if target.exists() and target.read_text(encoding="utf-8") == text:
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text, encoding="utf-8", newline="\n")


# Dasselbe Ergebnis mit weniger Arbeit
MOTION = [
    # Die Schluesselbilder einer Kurve sind sortiert: halbieren statt alle ansehen
    ("    for (int k = first; k <= last; ++k) {\n        if (when(k) == t) {\n            return value(k);\n        }\n        if (index(k) <= before) {\n            k0 = k;\n        }\n    }\n",
     "    {\n        const std::uint8_t* const table = m.at(key(first), static_cast<std::size_t>(num) * 8U);\n        const auto place = [&](int k) {\n            std::uint16_t v;\n            std::memcpy(&v, table + static_cast<std::size_t>(k - first) * 8U, 2);\n            return static_cast<int>(v >> 2U);\n        };\n        int lo = first, hi = last + 1;  // place(lo) <= before < place(hi)\n        while (hi - lo > 1) {\n            const int mid = (lo + hi) / 2;\n            (place(mid) <= before ? lo : hi) = mid;\n        }\n        k0 = lo;\n        if (when(k0) == t) {\n            while (k0 > first && when(k0 - 1) == t) {\n                --k0;\n            }\n            return value(k0);\n        }\n        if (k0 < last && when(k0 + 1) == t) {\n            return value(k0 + 1);\n        }\n    }\n"),
    # Matrizen und ihr Kehrwert: die letzte Zeile ist fast immer 0 0 0 1
    ("Mat4 mul(const Mat4& a, const Mat4& b) {\n    Mat4 r{};\n", AFFINE4 + "    Mat4 r{};\n"),
    ("Mat4 inverse(const Mat4& m) {\n    Mat4 inv{};\n", INVERSE4 + "    Mat4 inv{};\n"),
    # Little-Endian wie die Datei: direkt lesen
    ("        return static_cast<std::uint16_t>(p[0] | (p[1] << 8U));\n", "        std::uint16_t v;\n        std::memcpy(&v, p, 2);\n        return v;\n"),
    ("        return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8U) |\n               (static_cast<std::uint32_t>(p[2]) << 16U) | (static_cast<std::uint32_t>(p[3]) << 24U);\n", "        std::uint32_t v;\n        std::memcpy(&v, p, 4);\n        return v;\n"),
    # Eine Drehung um eine Achse aendert nur zwei Zeilen
    ("    Mat4 r = kUnit;\n    const std::size_t i = axis == 0", "    Mat4 r = m;\n    const std::size_t i = axis == 0"),
    ("    r[i * 4 + i] = c;\n    r[j * 4 + j] = c;\n    r[i * 4 + j] = s * sign;\n    r[j * 4 + i] = -s * sign;\n    return mul(r, m);\n",
     "    const float t = s * sign;\n    for (std::size_t k = 0; k < 16; k += 4) {\n        r[k + i] = c * m[k + i] - t * m[k + j];\n        r[k + j] = t * m[k + i] + c * m[k + j];\n    }\n    return r;\n"),
    # Nach dem Beugen eines Arms oder Beins nur neu rechnen, was daran haengt
    ("    const auto pass = [&] {\n        for (const std::size_t t : order_) {\n            out[t] = pose(", "    std::vector<char> dirty(n, 0);\n    const auto pass = [&](const std::size_t from, const std::size_t also) {\n        std::fill(dirty.begin(), dirty.end(), 0);\n        for (const std::size_t t : order_) {\n            const int up = carrier_[t] >= 0 ? carrier_[t] : parent_[t];\n            if (from < n && t != from && t != also && (up < 0 || !dirty[static_cast<std::size_t>(up)])) {\n                continue;\n            }\n            dirty[t] = 1;\n            out[t] = pose("),
    ("    pass();\n    for (const Limb& l : limbs_) {", "    pass(n, n);\n    for (const Limb& l : limbs_) {"),
    ("                stretch[m] = l1 / rest1;\n                pass();\n", "                stretch[m] = l1 / rest1;\n                pass(u, m);\n"),
    ("        moved[m] = 1;\n        pass();\n", "        moved[m] = 1;\n        pass(u, m);\n"),
    ("        moved[e] = 1;\n        pass();\n", "        moved[e] = 1;\n        pass(m, e);\n"),
    # Sinus und Kosinus zusammen, auf sechs Stellen genau
    ("    const float c = std::cos(a), s = std::sin(a);\n    Mat4 r = m;\n",
     "    float c, s;\n    {\n        const float q = a * 0.63661977F;\n        const int n = static_cast<int>(q < 0.0F ? q - 0.5F : q + 0.5F);\n        const float x = (a - static_cast<float>(n) * 1.5707855F) - static_cast<float>(n) * 1.0834e-5F, z = x * x;\n        const float si = x + x * z * (-1.6666654611e-1F + z * (8.3321608736e-3F - z * 1.9515295891e-4F));\n        const float co = 1.0F - 0.5F * z + z * z * (4.166664568e-2F + z * (-1.388731625e-3F + z * 2.443315711e-5F));\n        s = (n & 1) ? co : si;\n        c = (n & 1) ? si : co;\n        s = (n & 2) ? -s : s;\n        c = ((n + 1) & 2) ? -c : c;\n    }\n    Mat4 r = m;\n"),    ("""    const Mat4 d =
        mul(unscaled(source[static_cast<std::size_t>(s)]), source_rest_inverse_[static_cast<std::size_t>(s)]);
    Mat4 m = mul(swing[t], mul(turn_of(d), turn_of(target_rest_[t])));
""", """    /* 3DS: die Drehung eines Knochens haengt nur von der Vorlage ab; jeder weitere Durchlauf nimmt die gerechnete */
    if (!kh_turned_has[t]) {
        const Mat4 d =
            mul(unscaled(source[static_cast<std::size_t>(s)]), source_rest_inverse_[static_cast<std::size_t>(s)]);
        kh_turned[t] = mul(turn_of(d), turn_of(target_rest_[t]));
        kh_turned_has[t] = 1;
    }
    Mat4 m = kh_swung[t] ? mul(swing[t], kh_turned[t]) : kh_turned[t];
"""),
    ("void Retarget::order_bones() {\n", "static std::vector<Mat4> kh_turned;\nstatic std::vector<char> kh_turned_has, kh_swung;\n\nvoid Retarget::order_bones() {\n"),
    ("""    out.assign(n, kUnit);
    std::vector<Mat4> swing(n, kUnit);
    std::vector<Vec4> heads(n, {0.0F, 0.0F, 0.0F, 1.0F});
    std::vector<char> moved(n, 0);
    std::vector<float> stretch(n, 1.0F);
    std::vector<char> dirty(n, 0);
""", """    static std::vector<Mat4> swing; /* 3DS: nur der Hauptfaden rechnet hier; der Speicher bleibt */
    static std::vector<Vec4> heads;
    static std::vector<char> moved, dirty;
    static std::vector<float> stretch;
    out.resize(n);
    kh_turned.resize(n);
    kh_turned_has.assign(n, 0);
    kh_swung.assign(n, 0);
    swing.resize(n);
    heads.resize(n);
    moved.assign(n, 0);
    stretch.assign(n, 1.0F);
    dirty.resize(n);
"""),
    ("        swing[u] = mul(arc(minus(lower_way, hip), minus(knee, hip)), swing[u]);\n", "        {\n            const Mat4 a = arc(minus(lower_way, hip), minus(knee, hip));\n            swing[u] = kh_swung[u] ? mul(a, swing[u]) : a;\n            kh_swung[u] = 1;\n        }\n"),
    ("        swing[m] = mul(arc(minus(end_way, knee), minus(end, knee)), swing[m]);\n", "        {\n            const Mat4 a = arc(minus(end_way, knee), minus(end, knee));\n            swing[m] = kh_swung[m] ? mul(a, swing[m]) : a;\n            kh_swung[m] = 1;\n        }\n"),

]


MDLX = [
    ("    return import_mdlx(bytes.data(), bytes.size(), path.stem().string(), path.parent_path() / path.stem());\n",
     "    ImportedModel done = import_mdlx(bytes.data(), bytes.size(), path.stem().string(), path.parent_path() / path.stem());\n    kh_last_path = path.string(); // load_kh2_motions liest sie gleich noch einmal\n    kh_last_bytes = std::move(bytes);\n    return done;\n"),
    ("    std::ifstream in(path, std::ios::binary);\n", "    std::vector<std::uint8_t> bytes;\n    const bool in = kh_read_whole(path.string().c_str(), bytes);\n"),
    ("    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};\n", ""),
    ("namespace khdays::assets::kh2 {", '#include "../../../source/read_whole.h"\n\nnamespace khdays::assets::kh2 {'),
]


def symbol(name):
    m = re.search(rf"^{name} = (0x[0-9a-f]+);", (HERE / "build" / "gen" / "symbols.ld").read_text(), re.M)
    return m[1]


def main():
    chosen = sorted({p for pattern in SOURCES for p in PORT.glob(pattern)})
    for p in PORT.rglob("*.h"):
        rel = p.relative_to(PORT).as_posix()
        if rel.startswith("compat/") or rel == "runtime/core/window.h":
            continue
        text = p.read_text(encoding="utf-8", errors="replace")
        for before, after in PATCHES.get(rel, []):
            assert text.count(before) == 1, before
            text = text.replace(before, after)
        if rel == "hal/hal.h":
            # Dateien, die vorher <3ds.h> einbinden, behalten dessen Typen (gleich gross)
            start, end = text.index("typedef unsigned char u8;"), text.index("/* A native address as an integer")
            text = text[:start] + "#ifndef U64_MAX /* 3ds/types.h */\n" + text[start:end] + "#endif\n" + text[end:]
        if rel == "sound/snd7_internal.h": # Verweise sind DS-Adressen oder schon Zeiger des 3DS
            before = "return (uint8_t *)(snd7_ds_base + address);"
            assert before in text
            text = text.replace(before, "return (uint8_t *)(address >= 0x01ff8000u && address < 0x08000000u ? address + 0x08000000u : address);")
        if rel == "runtime/mods/model_parts.h":
            for before, after in [
                    ("    std::vector<std::uint32_t> indices;\n    int replacement = -1;\n", "    std::vector<std::uint32_t> indices;\n    int kh_seat = 0; // 3DS: 1 nur im Sitzen, -1 nur im Stehen\n    mutable struct KhSkin *kh_skin = nullptr; // 3DS: source/skin.c\n    mutable bool kh_tried = false;\n    int replacement = -1;\n"),
                    ("    std::vector<Mesh> meshes;\n    float scale = 1.0F;\n", "    std::vector<Mesh> meshes;\n    std::array<int, 4> kh_legs{-1, -1, -1, -1}; // 3DS: Oberschenkel und Wade links, rechts (`hide`)\n    float scale = 1.0F;\n"),
                    ("namespace khdays::model_parts {\n\nusing Mat", '#include "../../../../source/skin.h"\n\nnamespace khdays::model_parts {\n\nusing Mat'),
                    ("    std::vector<std::pair<std::size_t, std::size_t>> kh2_own_slots;\n", "    std::vector<std::pair<std::size_t, std::size_t>> kh2_own_slots;\n"
                     "    // 3DS: `more_skeleton`: Plaetze [from, to) mit Bewegungen eines weiteren Modells\n    struct KhMore {\n        std::size_t from, to;\n"
                     "        std::shared_ptr<const khdays::assets::kh2::MotionSkeleton> source;\n        std::shared_ptr<const khdays::assets::kh2::Retarget> retarget;\n    };\n    std::vector<KhMore> kh_more;\n"
                     "    // 3DS: `own_skeleton`: das Modell, fuer das die `own`-Bewegungen gemacht sind, und der Weg von dort hierher\n"
                     "    std::shared_ptr<const khdays::assets::kh2::MotionSkeleton> kh_own_source;\n    std::shared_ptr<const khdays::assets::kh2::Retarget> kh_own_retarget;\n"),
                    ("    std::vector<Mat> shown;\n", "    std::vector<Mat> shown;\n    Mat kh_shown_root = kIdentity; // 3DS: `shown` ist die Haut selbst, auf diesem Platz\n    std::vector<Mat> kh_soft; // 3DS: die Haltung vor einem harten Schnitt, wird kurz ausgeblendet\n    float kh_soft_left = 0.0F;\n"),
                    # Beide Matrizen haben fast immer die letzte Zeile 0 0 0 1
                    ("inline Mat mul(const Mat &a, const Mat &b)\n{\n    Mat r{};\n", AFFINE),
                    ("inline Mat inverse(const Mat &m)\n{\n", INVERSE_PARTS),
                    ("    std::vector<Mat> kh2_weapon_turn;", "    std::map<int, std::array<float, 3>> kh_grip; // 3DS: `weapon … grip`, je Gelenk des Spiels\n    std::vector<Mat> kh2_weapon_turn;"),
                    # ein Gegenstand mit `align … turn` darf neben seinem Gelenk sitzen: der Versatz steht in der Korrektur (sonst null)
                    ("    k[12] = at[0] - h[0];\n    k[13] = at[1] - h[1];\n    k[14] = at[2] - h[2];\n    return k;\n",
                     "    k[12] += at[0] - h[0];\n    k[13] += at[1] - h[1];\n    k[14] += at[2] - h[2];\n    return k;\n")]:
                assert text.count(before) == 1, before
                text = text.replace(before, after)
        if rel == "gfx/g3d.h":
            before = "    int32_t beyond_ds;    /*"
            assert text.count(before) == 1
            text = text.replace(before, "    int32_t skins;        /* 3DS: der Speicher ihrer KH2-Netze (source/skin.c) */\n    uint32_t serial;      /* 3DS: laufende Nummer */\n" + before)
            before = "void khdays_g3d_draw_end(void);"
            assert text.count(before) == 1
            text = text.replace(before, SKIN_H + before)
            before = "#define KHDAYS_G3D_MARKER 0x40"
            assert before in text
            text = text.replace(before, "#define KHDAYS_G3D_MESH 0x10000000 /* 3DS: ein ganzes Netz (khdays_g3d_mod_mesh) */\n" + before)
        put(OUT / rel, text)
    shutil.copyfile(HERE / "source" / "window.h", OUT / "runtime" / "core" / "window.h")
    names = []
    for p in chosen:
        rel = p.relative_to(PORT).as_posix()
        text = p.read_text(encoding="utf-8", errors="replace")
        for before, after in PATCHES.get(rel, []):
            if before not in text:
                raise SystemExit(f"{rel}: Stelle nicht gefunden: {before!r}")
            text = text.replace(before, after)
        if rel == "runtime/mods/model_load.cpp":
            text = text.replace("namespace khdays::model_parts {\n", "namespace khdays::model_parts {\n" + WELD, 1)
        if rel == "runtime/mods/names.cpp": # ohne das Herausschreiben aller Grafiken
            a, b = text.index("// Every piece of data a game file holds"), text.index("bool khdays_names_model_bmd0(")
            text = text[:a] + "} // namespace\n\n" + text[b:]
            a, b = text.index('extern "C" int khdays_names_dump_sheet('), text.index('extern "C" int khdays_names_model(')
            text = text[:a] + text[b:]
            a, b = text.index('extern "C" int khdays_names_texture('), len(text)
            text = text[:a]
        # feste DS-Adressen, die zum Zeiger werden
        text = re.sub(r"(\*\s*\)\s*)(0x0[2-7][0-9a-fA-F]{6}u?)\b", r"\1KH_DS(\2)", text)
        put(OUT / rel, text)
        names.append(rel)
    text = (PORT.parent / "assets" / "src" / "kh2_motion.cpp").read_text(encoding="utf-8")
    for before, after in MOTION:
        if text.count(before) != 1:
            raise SystemExit(f"kh2_motion.cpp: Stelle {text.count(before)}-mal gefunden: {before!r}")
        text = text.replace(before, after)
    put(OUT / "assets" / "kh2_motion.cpp", text)
    text = (PORT.parent / "assets" / "src" / "kh2_mdlx.cpp").read_text(encoding="utf-8")
    for before, after in MDLX:
        if text.count(before) != 1:
            raise SystemExit(f"kh2_mdlx.cpp: Stelle {text.count(before)}-mal gefunden: {before!r}")
        text = text.replace(before, after)
    put(OUT / "assets" / "kh2_mdlx.cpp", text)
    put(OUT / "khdays_ds_symbols.h", "#define KHDAYS_DS_gEntityMgr " + symbol("gEntityMgr") + "u\n#define KHDAYS_DS_data_0204be04 " + symbol("data_0204be04") + "u\n")
    put(HERE / "build" / "port.mk", "PORTSRC := " + " ".join(names) + "\n")
    print(len(names), "Dateien uebernommen")


if __name__ == "__main__":
    main()
