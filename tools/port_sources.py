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
sound/channels.c sound/snd7_*.c
runtime/core/pxi.c runtime/core/threads.c runtime/core/vram.c runtime/core/origin.c
runtime/mods/model*.cpp runtime/mods/names.cpp runtime/mods/face.cpp runtime/mods/room_animation.cpp
runtime/mods/secondary/*.cpp
runtime/camera/*.c runtime/input/analog.c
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
            if (i->second && now - uses[i->second.get()].seen > 180U && i->second->name.rfind("ba/ch/ro/", 0) != 0 &&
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
    const int done = khdays_g3d_mod_skin(mesh.kh_skin, skin.front().data(), static_cast<int>(skin.size()), proj, &material, attr,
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
AGAIN = '''// 3DS: ferne oder unsichtbare Gegner bewegen sich nur bei jeder zweiten 3D-Liste neu; dazwischen traegt ihr Platz die
// letzte Haltung weiter. Figuren mit Umhang oder Waffe (Roxas, die Organisation) rechnen immer.
struct KhKept {
    Mat back;                // vom Platz der Figur weg
    std::vector<Mat> skin;
    std::remove_reference_t<decltype(node_results[drawn_object])> results;
    const void *model = nullptr;
    u32 vblank = 0;
    int age = 0;
};
static std::map<const void *, KhKept> kh_kept;
static bool in_view(const Model &m, const Mat &proj, float &ymin, float &ymax);

static bool kh_may_keep(const Model &m)
{
    if (drawn_object == nullptr || !m.kh2_motions || m.secondary || m.own || m.own_motion || !m.held_name.empty() || !saved_joints.empty())
        return false;
    return std::all_of(m.kh2_weapon.begin(), m.kh2_weapon.end(), [](int j) { return j < 0; });
}

static bool kh_again(const Model &m, const Mat &root, const Mat &proj)
{
    if (!kh_may_keep(m))
        return false;
    const auto it = kh_kept.find(drawn_object);
    const u32 now = khdays_events_vblank_count();
    if (it == kh_kept.end() || it->second.model != &m || now - it->second.vblank > 12U || it->second.age >= 3)
        return false;
    KhKept &k = it->second;
    const Mat by = mul(root, k.back);
    skin.resize(k.skin.size());
    for (std::size_t j = 0; j < k.skin.size(); ++j)
        skin[j] = mul(by, k.skin[j]);
    float top, low;
    const float away = root[12] * root[12] + root[13] * root[13] + root[14] * root[14];
    if (in_view(m, proj, top, low) && (k.age >= 1 || away < 7.0F * 7.0F))
        return false;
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
    k.back = inverse(root);
    k.skin = skin;
    k.results = node_results[drawn_object];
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
SOFT = """        constexpr float kSoft = 6.0F;
        if (kh_soft_moves != 0 && m.name.find("roxas") != std::string::npos) {
            bool hurt = in_air || cutting != nullptr;
            for (const Playing &p : playing)
                hurt = hurt || (p.ratio > 0.0F && m.kh2_air.contains(p.name));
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
                if (share > 0.0F)
                    for (std::size_t j = 0; j < skin.size(); ++j) {
                        const Mat both[2] = {mul(base, actor.kh_soft[j]), mul(skin[j], m.kh2_rest[j])};
                        const float weight[2] = {share, 1.0F - share};
                        skin[j] = mul(khdays::models::blend_frames(both, weight, 2), m.joints[j].inverse_bind);
                    }
            }
        }
        actor.kh_shown_root = base;
        actor.shown = skin;
"""
PATCHES = {
    # Aermel: je 3D-Bild wird nur einer neu an die Hand angepasst, die Feder glaettet dazwischen
    "runtime/mods/cuff_fit.h": [
        ("    HandVec at{}, moving{};\n};\n", "    HandVec at{}, moving{};\n    CuffFit::Target kh_target{}; // 3DS: die letzte Anpassung\n    bool kh_turn = false;\n};\n"),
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
        ("    if (static_cast<std::uintptr_t>(reinterpret_cast<const unsigned char *>(&here) - khdays_window) >= 0x100000000ULL) {", "    if (static_cast<void>(here), false) {"),
        # Zeitmessung fuers Protokoll: Pose, Ecken verformen, Dreiecke abgeben
        ("namespace khdays::model_parts {\n\nvoid trace_floor", 'extern "C" unsigned long long svcGetSystemTick(void);\nextern "C" { unsigned long long kh_model_ticks[5]; }\n\nnamespace khdays::model_parts {\n\nvoid trace_floor'),
        ("    const uint32_t tex = (7u << 26)", "    float ymin, ymax;\n    const bool seen = in_view(m, proj, ymin, ymax);\n    kh_model_ticks[0] += svcGetSystemTick() - kh_draw_began;\n    if (!seen) {\n        ++kh_model_ticks[4];\n        khdays_g3d_set_clip_owner(0);\n        return;\n    }\n    const uint32_t tex = (7u << 26)"),
        ("        clip.resize(mesh.vertices.size());\n", "        const auto began = svcGetSystemTick();\n        if (skinned(mesh, attr, tex, picture, offset, unskinned, proj.data(), ymin, ymax)) {\n            kh_model_ticks[2] += svcGetSystemTick() - began;\n            continue;\n        }\n        clip.resize(mesh.vertices.size());\n"),
        ("        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {\n            const KhdaysG3dClipVertex tri[3]", "        const auto bent = svcGetSystemTick();\n        kh_model_ticks[1] += bent - began;\n        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {\n            const KhdaysG3dClipVertex tri[3]"),
        ('extern "C" void khdays_models_draw_begin(const void *resource, const void *render_obj)\n{\n', ROOM + 'extern "C" void khdays_models_draw_begin(const void *resource, const void *render_obj)\n{\n'),
        ("    if (it == models.end()) {\n        char name[160], relative[200]", "    if (it == models.end()) {\n        const u32 kh_now = khdays_events_vblank_count();\n        if (const auto w = later.find(key); w != later.end() && static_cast<s32>(w->second - kh_now) > 0)\n            return;\n        if (!make_room(kh_now))\n            return;\n        char name[160], relative[200]"),
        ("        std::unique_ptr<Model> loaded;\n        const bool named = khdays_names_model(file, offset, name, sizeof(name)) != 0;\n", "        std::unique_ptr<Model> loaded;\n        const bool named = khdays_names_model(file, offset, name, sizeof(name)) != 0;\n        try {\n"),
        ("        it = models.emplace(key, std::move(loaded)).first;\n", "        } catch (const std::bad_alloc &) {\n            kh_log(\"KH2-Modelle: fuer %s fehlt Speicher, bald noch einmal\", key);\n            later[key] = kh_now + 90U;\n            make_room(kh_now, true);\n            return;\n        }\n        later.erase(key);\n        it = models.emplace(key, std::move(loaded)).first;\n"),
        ("    model_start = static_cast<const unsigned char *>(resource);\n    if (active != nullptr && active->own) {", "    if (active != nullptr && too_many(*active, khdays_events_vblank_count()))\n        active = nullptr;\n    model_start = static_cast<const unsigned char *>(resource);\n    if (active != nullptr && active->own) {"),
        ("void draw(Model &m)\n{\n", WHOLE + SHADE + AGAIN + "void draw(Model &m)\n{\n    const auto kh_draw_began = svcGetSystemTick();\n"),
        ("        play_kh2(m, scaled_root);\n", "        {\n            const auto began = svcGetSystemTick();\n            play_kh2(m, scaled_root);\n            kh_model_ticks[3] += svcGetSystemTick() - began;\n        }\n        if (const auto still = m.ds_turns.find(\"\"); still != m.ds_turns.end()) {\n            // Kapuze und Kordeln haengen fest (tools/kh2_pack.py), auch wenn eine KH2-Bewegung spielt\n            for (const auto &[j, turn] : still->second) {\n                if ((j != 101 && j != 103 && j != 220) || m.joints.size() != 308 || m.joints[j].parent < 0)\n                    continue;\n                const Mat &bind = m.joints[j].bind;\n                skin[j] = mul(skin[static_cast<std::size_t>(m.joints[j].parent)], mul(inverse(bind), mul(turn, bind)));\n                for (std::size_t k = j + 1; k < j + 4 && m.joints[k].parent == static_cast<int>(k) - 1; ++k)\n                    skin[k] = skin[j];\n            }\n        }\n"),
        ("mesh.vertex_alpha == VertexAlpha::blended, mesh.sky);\n        }\n    }\n", "mesh.vertex_alpha == VertexAlpha::blended, mesh.sky);\n        }\n        kh_model_ticks[2] += svcGetSystemTick() - bent;\n    }\n    ++kh_model_ticks[4];\n"),
        ("    const Mat scaled_root = mul(root, scale);\n", "    const Mat scaled_root = mul(root, scale);\n    if (!kh_again(m, scaled_root, proj)) {\n"),
        ("    const Mat unskinned = scaled_root;", "    kh_keep(m, scaled_root);\n    }\n    const Mat unskinned = scaled_root;"),
        # die Ruhelage je Gelenk liegt schon umgekehrt bereit
        ("        const auto rest = [&](std::size_t j) { return inverse(m.joints[j].inverse_bind); };\n",
         "        const bool ready = m.kh2_rest.size() == m.joints.size();\n        const auto rest = [&](std::size_t j) { return ready ? m.kh2_rest[j] : inverse(m.joints[j].inverse_bind); };\n"),
        ("        return mul(mul(skin[j], inverse(m.joints[j].inverse_bind)), unscale);", "        return mul(mul(skin[j], m.kh2_rest.size() == m.joints.size() ? m.kh2_rest[j] : inverse(m.joints[j].inverse_bind)), unscale);"),
        # Bodenschatten: das fertige Netz noch einmal, vom Grafikchip auf den Boden gelegt
        ("    const uint32_t game_alpha = (material.attr >> 16) & 31u;\n    for (const Mesh &mesh : m.meshes) {\n",
         "    const uint32_t game_alpha = (material.attr >> 16) & 31u;\n    kh_shade(scaled_root);\n    for (const Mesh &mesh : m.meshes) {\n"),
        ("    ++kh_model_ticks[4];\n    khdays_g3d_set_clip_owner(0);\n}\n\n// Whether `path`", "    khdays_g3d_mod_shade(nullptr, nullptr, nullptr, 0);\n    ++kh_model_ticks[4];\n    khdays_g3d_set_clip_owner(0);\n}\n\n// Whether `path`"),
    ],
    # Jede Dreiecksecke kommt einzeln aus der Datei: gleiche zusammenlegen, sonst wird jede dreimal verformt.
    "runtime/mods/model_load.cpp": [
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
    ],
    # Zeichen fuer Zeichen von der SD-Karte zu lesen dauert Sekunden
    "runtime/mods/model_kh2_motions.cpp": [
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
        ("namespace khdays::model_parts {\n", '#include "../../../../source/read_whole.h"\nextern "C" int kh_soft_moves;\n\nnamespace khdays::model_parts {\n'),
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
     "    float c, s;\n    {\n        const float q = a * 0.63661977F;\n        const int n = static_cast<int>(q < 0.0F ? q - 0.5F : q + 0.5F);\n        const float x = (a - static_cast<float>(n) * 1.5707855F) - static_cast<float>(n) * 1.0834e-5F, z = x * x;\n        const float si = x + x * z * (-1.6666654611e-1F + z * (8.3321608736e-3F - z * 1.9515295891e-4F));\n        const float co = 1.0F - 0.5F * z + z * z * (4.166664568e-2F + z * (-1.388731625e-3F + z * 2.443315711e-5F));\n        s = (n & 1) ? co : si;\n        c = (n & 1) ? si : co;\n        s = (n & 2) ? -s : s;\n        c = ((n + 1) & 2) ? -c : c;\n    }\n    Mat4 r = m;\n"),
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
                    ("    std::vector<std::uint32_t> indices;\n    int replacement = -1;\n", "    std::vector<std::uint32_t> indices;\n    mutable struct KhSkin *kh_skin = nullptr; // 3DS: source/skin.c\n    mutable bool kh_tried = false;\n    int replacement = -1;\n"),
                    ("namespace khdays::model_parts {\n\nusing Mat", '#include "../../../../source/skin.h"\n\nnamespace khdays::model_parts {\n\nusing Mat'),
                    ("    std::vector<Mat> shown;\n", "    std::vector<Mat> shown;\n    Mat kh_shown_root = kIdentity; // 3DS: `shown` ist die Haut selbst, auf diesem Platz\n    std::vector<Mat> kh_soft; // 3DS: die Haltung vor einem harten Schnitt, wird kurz ausgeblendet\n    float kh_soft_left = 0.0F;\n"),
                    # Beide Matrizen haben fast immer die letzte Zeile 0 0 0 1
                    ("inline Mat mul(const Mat &a, const Mat &b)\n{\n    Mat r{};\n", AFFINE),
                    ("inline Mat inverse(const Mat &m)\n{\n", INVERSE_PARTS)]:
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
