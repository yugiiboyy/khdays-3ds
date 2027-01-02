/* Maentel und Schluesselanhaenger schwingen mit (optionen.txt: stoff). Die Stoffrechnung von khdays-port (secondary/) kostet je
 * Figur zu viel fuer den 3DS; hier haengen nur Punkte an den Knochen des Mantels bzw. der Kette: traege Masse, Zug zur Haltung der
 * Bewegung, feste Laenge, hoechster Winkel, und Beine schieben die Bahnen vor sich her. */
#include "../build/port/runtime/mods/model_parts.h"
#include <cmath>
#include <unordered_map>
#include <vector>

extern "C" {
int kh_cloth = 1;
unsigned long long kh_sway_ticks;
unsigned long long svcGetSystemTick(void);
void kh_log(const char *format, ...);
int LoadGlobalU16At0(void);
extern char kh_swing_text[160];
extern int kh_swing_frame;
}

namespace khdays::model_parts {
namespace {

using V = std::array<float, 3>;
V add(const V &a, const V &b, float s = 1.0F) { return {a[0] + b[0] * s, a[1] + b[1] * s, a[2] + b[2] * s}; }
V sub(const V &a, const V &b) { return add(a, b, -1.0F); }
float dot(const V &a, const V &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(const V &a) { return std::sqrt(dot(a, a)); }

float smooth(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3.0F - 2.0F * t); }

struct Point {
    int parent = -1, joint = -1, child = -1;
    int depth = 0, strip = 0;      /* Reihe ab dem Guertel, Bahn */
    int side[2] = {-1, -1};        /* Nachbarn in derselben Reihe */
    std::vector<int> joints; /* drehen sich mit diesem Punkt */
    std::array<float, 4> clear{};
    float lap[2] = {0, 0}, shin = 0; /* beim Sitzen: Anteil am linken und rechten Bein, und wie weit unter dem Knie */
};
struct Rig {
    bool chain = false;
    float cm = 1; /* ein Zentimeter in Einheiten des Modells */
    int legs[6] = {-1, -1, -1, -1, -1, -1}, hips = -1;
    int foot[6] = {-1, -1, -1, -1, -1, -1}; /* Ferse, Ballen, Spitze links und rechts: der Knochen ... */
    V sole[6]{};                            /* ... und der Punkt der Sohle in Ruhe */
    std::vector<std::array<int, 2>> limbs;  /* alle Knochen der Beine: Knochen, 0-2 links (Schenkel, Wade, Fuss), 3-5 rechts */
    std::vector<Point> points; /* Eltern zuerst; 0 und die ohne Eltern sitzen fest */
};
struct Actor {
    const Rig *rig = nullptr;
    u32 vblank = 0;
    std::vector<V> now, old;
    float phase = 0;
    float lap[2] = {0, 0}; /* wie weit der Schenkel angehoben ist, geglaettet */
};
std::unordered_map<const Model *, Rig> rigs;
std::unordered_map<const void *, Actor> actors;

int named(const Model &m, int bone)
{
    const std::string name = "kh2_" + std::to_string(bone);
    for (std::size_t j = 0; j < m.joints.size(); ++j)
        if (m.joints[j].name == name)
            return static_cast<int>(j);
    return -1;
}

V rest_of(const Model &m, int j) { return translation(inverse(m.joints[static_cast<std::size_t>(j)].inverse_bind)); }

/* Abstand zu einer Strecke, `at`: der naechste Punkt auf ihr */
float beside(const V &p, const V &a, const V &b, V &at)
{
    const V d = sub(b, a);
    const float n = dot(d, d);
    float t = n > 0 ? dot(sub(p, a), d) / n : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    at = add(a, d, t);
    return len(sub(p, at));
}

const Rig &rig_of(const Model &m)
{
    if (const auto it = rigs.find(&m); it != rigs.end() && (it->second.points.empty() || static_cast<std::size_t>(it->second.points.back().joint) < m.joints.size()))
        return it->second;
    Rig r;
    int root = -1;
    if (m.joints.size() >= 230) { /* Figuren im Mantel: seine neun Bahnen haengen alle unter Knochen 24 */
        root = named(m, 24);
        int kids = 0;
        for (const Joint &j : m.joints) kids += root >= 0 && j.parent == root;
        if (kids < 7) root = -1;
        static const int leg[6] = {5, 6, 9, 14, 15, 18};
        for (int i = 0; i < 6; ++i) r.legs[i] = named(m, leg[i]);
        r.hips = named(m, 3);
        for (int i = 0; i < 2; ++i) {
            const int toe = named(m, 11 + 9 * i);
            r.foot[i * 3] = r.legs[i * 3 + 2], r.foot[i * 3 + 1] = r.foot[i * 3 + 2] = toe >= 0 ? toe : r.legs[i * 3 + 2];
        }
        if (r.hips < 0) root = -1;
        for (const int l : r.legs) if (l < 0) root = -1;
    } else if (m.joints.size() >= 10 && m.joints.size() <= 16 && named(m, 11) >= 0) { /* Schluesselschwert */
        root = named(m, 2);
        r.chain = true;
    }
    if (root >= 0) {
        std::vector<int> of(m.joints.size(), -1);
        Point top;
        top.joint = root;
        r.points.push_back(top);
        of[static_cast<std::size_t>(root)] = 0;
        float high = 0;
        for (std::size_t j = 0; j < m.joints.size(); ++j) high = std::max(high, std::fabs(rest_of(m, static_cast<int>(j))[1]));
        r.cm = high < 10.0F ? 0.01F : 1.0F;
        const float far = r.cm;
        if (!r.chain)
            for (int i = 0; i < 2; ++i) {
                const V ankle = rest_of(m, r.legs[i * 3 + 2]), toe = rest_of(m, r.foot[i * 3 + 1]);
                r.sole[i * 3] = {ankle[0], r.cm, ankle[2] - 5.0F * r.cm};
                r.sole[i * 3 + 1] = {toe[0], r.cm, toe[2]};
                r.sole[i * 3 + 2] = {toe[0], r.cm * 2.0F, toe[2] + 8.0F * r.cm};
            }
        for (std::size_t j = 0; !r.chain && j < m.joints.size(); ++j)
            for (int u = static_cast<int>(j), found = 0; u >= 0 && !found; u = m.joints[static_cast<std::size_t>(u)].parent)
                for (int i = 0; i < 6 && !found; ++i)
                    if (u == r.legs[i]) r.limbs.push_back({static_cast<int>(j), i}), found = 1;
        for (std::size_t j = 0; j < m.joints.size(); ++j) {
            const int up = m.joints[j].parent;
            if (up < 0 || of[static_cast<std::size_t>(up)] < 0 || of[j] >= 0) continue;
            const int p = of[static_cast<std::size_t>(up)];
            const V here = rest_of(m, static_cast<int>(j));
            if (p != 0 && len(sub(here, rest_of(m, r.points[static_cast<std::size_t>(p)].joint))) < far) {
                of[j] = p;
                r.points[static_cast<std::size_t>(p)].joints.push_back(static_cast<int>(j));
                continue;
            }
            Point n;
            n.parent = p;
            n.joint = static_cast<int>(j);
            n.joints = {static_cast<int>(j)};
            n.depth = r.points[static_cast<std::size_t>(p)].depth + 1;
            n.strip = p == 0 ? static_cast<int>(r.points.size()) : r.points[static_cast<std::size_t>(p)].strip;
            if (!r.chain)
                for (int c = 0; c < 4; ++c) {
                    V at;
                    const int a = c / 2 * 3 + c % 2;
                    const float d = beside(here, rest_of(m, r.legs[a]), rest_of(m, r.legs[a + 1]), at);
                    n.clear[static_cast<std::size_t>(c)] = std::min((c % 2 == 0 ? 12.0F : 11.5F) * r.cm, d * 0.95F) / r.cm;
                }
            if (!r.chain) { /* zu welchem Bein der Stoff beim Sitzen gehoert; hinten bleibt er liegen */
                const V a = rest_of(m, r.legs[0]), b = rest_of(m, r.legs[3]), knee = rest_of(m, r.legs[1]);
                const float gap = b[0] - a[0];
                const float across = smooth(gap != 0 ? (here[0] - a[0]) / gap : 0.5F);
                const float front = smooth(((here[2] - a[2]) / r.cm + 7.0F) / 8.0F);
                n.lap[0] = (1.0F - across) * front;
                n.lap[1] = across * front;
                n.shin = smooth(0.5F - (here[1] - knee[1]) / (16.0F * r.cm));
            }
            of[j] = static_cast<int>(r.points.size());
            if (r.points[static_cast<std::size_t>(p)].child < 0) r.points[static_cast<std::size_t>(p)].child = of[j];
            r.points.push_back(n);
        }
        /* der Stoff haengt zwischen den Bahnen zusammen: die zwei naechsten Punkte derselben Reihe */
        if (!r.chain)
            for (std::size_t i = 1; i < r.points.size(); ++i) {
                float best[2] = {30.0F * r.cm, 30.0F * r.cm};
                const V here = rest_of(m, r.points[i].joint);
                for (std::size_t k = 1; k < r.points.size(); ++k) {
                    if (k == i || r.points[k].depth != r.points[i].depth || r.points[k].strip == r.points[i].strip) continue;
                    const float d = len(sub(here, rest_of(m, r.points[k].joint)));
                    if (d < best[0]) {
                        best[1] = best[0], r.points[i].side[1] = r.points[i].side[0];
                        best[0] = d, r.points[i].side[0] = static_cast<int>(k);
                    } else if (d < best[1]) {
                        best[1] = d, r.points[i].side[1] = static_cast<int>(k);
                    }
                }
            }
        kh_log("Stoff: %s: %s, %d Punkte, Einheit %.2f", m.name.c_str(), r.chain ? "Kette" : "Mantel", static_cast<int>(r.points.size()), static_cast<double>(r.cm));
    }
    return rigs[&m] = std::move(r);
}

Mat turned(const V &from, const V &to, const V &a, const V &b) /* dreht a auf b und bringt `from` nach `to` */
{
    const float la = len(a), lb = len(b);
    Mat r = kIdentity;
    if (la > 1e-5F && lb > 1e-5F) {
        const V u{a[0] / la, a[1] / la, a[2] / la}, v{b[0] / lb, b[1] / lb, b[2] / lb};
        const V w{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const float c = dot(u, v), k = c > -0.999F ? 1.0F / (1.0F + c) : 0.0F;
        r[0] = c + w[0] * w[0] * k, r[1] = w[2] + w[0] * w[1] * k, r[2] = -w[1] + w[0] * w[2] * k;
        r[4] = -w[2] + w[0] * w[1] * k, r[5] = c + w[1] * w[1] * k, r[6] = w[0] + w[1] * w[2] * k;
        r[8] = w[1] + w[0] * w[2] * k, r[9] = -w[0] + w[1] * w[2] * k, r[10] = c + w[2] * w[2] * k;
    }
    const V t = sub(to, vec(r, from));
    r[12] = t[0], r[13] = t[1], r[14] = t[2];
    return r;
}

} // namespace

void kh_sway(const Model &m, std::vector<Mat> &skin)
{
#ifdef KH_SWING
    if (m.name.find("roxas") != std::string::npos && drawn_has_camera) { /* Test: Weg der Schwerthand (kh2_250) je Bild */
        static V last{};
        const int hand = named(m, 250);
        if (hand >= 0) {
            const V at = point(inverse(drawn_camera), point(skin[static_cast<std::size_t>(hand)], rest_of(m, hand)));
            if (kh_swing_frame >= 0) kh_log("Schwung %s Hand %d", kh_swing_text, static_cast<int>(len(sub(at, last)) * 100.0F));
            last = at;
        }
    }
#endif
    if (!kh_cloth || drawn_object == nullptr || !drawn_has_camera) return;
    const Rig &rig = rig_of(m);
    if (rig.points.empty()) return;
    const auto began = svcGetSystemTick();
    const Mat back = inverse(drawn_camera);
    static std::vector<V> pose;
    const std::size_t n = rig.points.size();
    pose.resize(n);
    const auto world = [&](int j) { return point(back, point(skin[static_cast<std::size_t>(j)], rest_of(m, j))); };
    for (std::size_t i = 0; i < n; ++i) pose[i] = world(rig.points[i].joint);
    V leg[6]{}, sole[6]{}, hips{};
    float unit; /* ein Zentimeter der Figur in der Welt */
    {
        const Mat &s = skin[static_cast<std::size_t>(rig.points[0].joint)];
        unit = len({s[0], s[1], s[2]}) * rig.cm;
    }
    if (!rig.chain) {
        for (int i = 0; i < 6; ++i) leg[i] = world(rig.legs[i]), sole[i] = point(back, point(skin[static_cast<std::size_t>(rig.foot[i])], rig.sole[i]));
        hips = world(rig.hips);
    }
    /* weit weg sieht man es nicht */
    const V eye = point(drawn_camera, pose[0]);
    if (len(eye) > 1400.0F * unit) {
        actors.erase(drawn_object);
        return;
    }
    const u32 now = khdays_events_vblank_count();
    if (actors.size() > 24) std::erase_if(actors, [&](const auto &e) { return now - e.second.vblank > 300U; });
    /* zwei Schwerter koennen am selben Objekt haengen: das Modell gehoert zum Schluessel */
    Actor &a = actors[reinterpret_cast<const char *>(drawn_object) + (reinterpret_cast<std::uintptr_t>(&m) >> 4 & 3)];
    const bool fresh = a.rig != &rig || a.now.size() != n || now - a.vblank > 20U || len(sub(a.now[0], pose[0])) > 120.0F * unit;
    if (fresh) {
        a.rig = &rig;
        a.now = a.old = pose;
        a.vblank = now;
    }
    const u32 passed = now - a.vblank;
    const int steps = passed > 4U ? 4 : static_cast<int>(passed);
    a.vblank = now;
    /* Sitzen: der Stoff liegt auf den angehobenen Schenkeln und faellt vor den Schienbeinen, statt durch sie hindurch zu haengen.
     * `aim` ist die Haltung, der er folgt; `pose` bleibt die der Bewegung (von ihr aus wird die Haut gedreht). */
    static std::vector<V> aim;
    aim = pose;
    if (!rig.chain) {
        const Mat &h = skin[static_cast<std::size_t>(rig.hips)];
        const V o = point(back, point(h, {0, 0, 0})), down = sub(point(back, point(h, {0, -1, 0})), o), ahead = sub(point(back, point(h, {0, 0, 1})), o);
        const float ld = len(down), la = len(ahead);
        for (int side = 0; side < 2; ++side) {
            const V thigh = sub(leg[side * 3 + 1], leg[side * 3]);
            const float lt = len(thigh);
            float up = 0;
            if (lt > 1e-5F && ld > 1e-6F && la > 1e-6F) {
                /* angehoben gegen die Huefte oder gegen das Lot: wer sich im Sitzen zuruecklehnt, hat die Schenkel trotzdem waagerecht */
                const float along = std::fmin(dot(thigh, down) / (lt * ld), -thigh[1] / lt);
                up = smooth((0.62F - along) / 0.36F) * smooth((dot(thigh, ahead) / (lt * la) + 0.3F) / 0.3F);
            }
            const float k = fresh ? 1.0F : std::fmin(1.0F, ((LoadGlobalU16At0() & 4) != 0 ? 0.3F : 0.09F) * static_cast<float>(steps));
            a.lap[side] += (up - a.lap[side]) * k;
        }
        if (a.lap[0] > 0.01F || a.lap[1] > 0.01F)
            for (std::size_t i = 1; i < n; ++i) {
                const Point &p = rig.points[i];
                if (p.parent == 0) continue;
                V rest = rest_of(m, p.joint);
                /* ums Knie herum mehr Abstand: zwischen zwei Reihen kuerzt der Stoff die Ecke ab, und das Knie kaeme durch */
                const float knee = std::fabs(rest[1] - rest_of(m, rig.legs[1])[1]) / (32.0F * rig.cm);
                rest[2] += 3.5F * rig.cm * smooth(1.2F - knee);
                for (int side = 0; side < 2; ++side) {
                    const float w = p.lap[side] * a.lap[side];
                    if (w < 0.01F) continue;
                    const V on = point(back, point(skin[static_cast<std::size_t>(rig.legs[side * 3])], rest));
                    const V below = point(back, point(skin[static_cast<std::size_t>(rig.legs[side * 3 + 1])], rest));
                    aim[i] = add(aim[i], sub(add(on, sub(below, on), p.shin), pose[i]), w);
                }
            }
        if (fresh) a.now = a.old = aim;
    }
    const V start = a.now[0];
    /* Ruhig (1): der Stoff macht einen Teil des Weges der Figur mit, statt bei jedem Lauf und Schlag ganz hinterherzuhaengen, und
     * pendelt sich schneller aus. Lebhaft (2): wie bis Version 21. */
    const bool lively = kh_cloth >= 2;
    const float carry = lively ? 0.0F : rig.chain ? 0.35F : 0.5F, keep = rig.chain ? lively ? 0.965F : 0.93F : lively ? 0.925F : 0.88F;
    const float least = lively ? 0.57F : 0.72F, rise = lively ? 0.822F : 0.694F; /* Kosinus und Sinus des hoechsten Winkels */
    for (int s = 0; s < steps; ++s) {
        a.phase += 0.045F;
        const V top = add(start, sub(pose[0], start), static_cast<float>(s + 1) / static_cast<float>(steps));
        const V lag = sub(top, pose[0]); /* die Figur ist in diesem Teilschritt noch nicht ganz da */
        const V way_on = sub(top, a.now[0]);
        a.old[0] = a.now[0];
        a.now[0] = top;
        if (carry > 0)
            for (std::size_t i = 1; i < n; ++i) a.now[i] = add(a.now[i], way_on, carry), a.old[i] = add(a.old[i], way_on, carry);
        for (std::size_t i = 1; i < n; ++i) {
            const Point &p = rig.points[i];
            const auto up = static_cast<std::size_t>(p.parent);
            const V goal = add(aim[i], lag);
            V way = sub(aim[i], aim[up]);
            const float size = len(sub(pose[i], pose[up])), reach = len(way);
            const float lap = p.lap[0] * a.lap[0] + p.lap[1] * a.lap[1];
            if (lap > 0.01F && reach > 1e-5F) way = {way[0] * size / reach, way[1] * size / reach, way[2] * size / reach};
            if (up == 0) { /* am Guertel bzw. am Griff fest */
                a.old[i] = a.now[i];
                a.now[i] = goal;
                continue;
            }
            V x = a.now[i];
            const V speed = sub(x, a.old[i]);
            a.old[i] = x;
            x = add(x, speed, keep);
            x[1] -= (rig.chain ? 981.0F : 420.0F) * unit / 3600.0F;
            const V hang = add(a.now[up], way);
            if (rig.chain) {
                x = add(x, sub(hang, x), lively ? 0.004F : 0.02F);
            } else {
                /* oben fuehrt der Koerper, der Saum folgt weich */
                static const float hold[5] = {0.16F, 0.16F, 0.095F, 0.06F, 0.042F};
                x = add(x, sub(hang, x), hold[p.depth > 4 ? 4 : p.depth] * (lively ? 1.0F : 1.4F) + 0.6F * lap);
                for (const int k : p.side) {
                    if (k < 0) continue;
                    const auto q = static_cast<std::size_t>(k);
                    x = add(x, sub(add(a.now[q], sub(aim[i], aim[q])), x), 0.07F);
                }
                /* ein Hauch Wind, der als Welle ueber den Stoff laeuft */
                const float gust = std::sin(a.phase - 0.7F * static_cast<float>(p.depth) + 0.15F * static_cast<float>(p.strip)) * (lively ? 0.02F : 0.008F) * unit * static_cast<float>(p.depth);
                x[0] += gust;
                x[2] += gust * 0.6F;
                for (int c = 0; c < 4; ++c) {
                    V at;
                    const int l = c / 2 * 3 + c % 2;
                    const V la = add(leg[l], lag), lb = add(leg[l + 1], lag);
                    const float want = p.clear[static_cast<std::size_t>(c)] * unit, d = beside(x, la, lb, at);
                    if (d >= want) continue;
                    V out = sub(x, at), away = sub(goal, add(hips, lag));
                    away[1] = 0;
                    if (dot(out, away) < 0 || d < 1e-5F) out = away;
                    const float o = len(out);
                    if (o > 1e-5F) x = add(at, out, want / o);
                }
            }
            /* zweimal: die feste Laenge zieht den Stoff nach dem Schieben wieder ein Stueck zurueck */
            for (int round = rig.chain ? 1 : 0; round < 2; ++round) {
                if (!rig.chain) {
                    /* Ein ausschreitendes Bein schiebt die Bahnen vor sich her, auch wenn es zwischen zweien liegt: in seiner Richtung
                     * liegt der Stoff auf gleicher Hoehe immer vor ihm. */
                    for (int side = 0; side < 2; ++side) {
                        const V *const l = &leg[side * 3];
                        const float y = x[1] - lag[1];
                        const int low = y < l[1][1];
                        const V &from = l[low], &to = l[low + 1];
                        const float drop = from[1] - to[1];
                        if (y > l[0][1] || drop < 1e-4F) continue;
                        const float t01 = std::fmin(1.0F, std::fmax(0.0F, (from[1] - y) / drop));
                        const V on = add(add(from, sub(to, from), t01), lag);
                        float ux = on[0] - l[0][0] - lag[0], uz = on[2] - l[0][2] - lag[2];
                        const float stride = std::sqrt(ux * ux + uz * uz);
                        if (stride < 5.0F * unit) continue;
                        ux /= stride, uz /= stride;
                        const V &root = pose[static_cast<std::size_t>(p.strip)];
                        const float rx = root[0] - hips[0], rz = root[2] - hips[2], rl = std::sqrt(rx * rx + rz * rz);
                        if (rl < 1e-5F || (rx * ux + rz * uz) / rl < 0.25F) continue; /* eine Bahn auf der anderen Seite */
                        const float dx = x[0] - on[0], dz = x[2] - on[2];
                        const float ahead = dx * ux + dz * uz, across = (dx * uz - dz * ux) / (17.0F * unit);
                        if (across * across >= 1.0F) continue;
                        const float want = 9.0F * unit * std::sqrt(1.0F - across * across);
                        if (ahead >= want) continue;
                        const float k = std::fmin(1.0F, (stride / unit - 5.0F) / 8.0F) * (want - ahead) * (1.0F - lap);
                        x[0] += ux * k, x[2] += uz * k;
                    }
                }
                if (!rig.chain && p.depth >= 3) {
                    /* Der Fuss: beim Laufen steht die Sohle hinter dem Knoechel und kaeme durch den Stoff. Zwischen zwei Reihen (und
                     * am Saum darunter) zaehlt, wo die Bahn auf Hoehe der Sohle ist. */
                    const V &above = a.now[up];
                    const V &root = pose[static_cast<std::size_t>(p.strip)];
                    const float rx = root[0] - hips[0], rz = root[2] - hips[2], rl = std::sqrt(rx * rx + rz * rz);
                    for (int f = 0; f < 6 && rl > 1e-5F; ++f) {
                        const V &joint = leg[f / 3 * 3];
                        const V at = add(sole[f], lag);
                        const float fall = above[1] - x[1];
                        if (fall < 2.0F * unit) continue;
                        const float t = (above[1] - at[1]) / fall;
                        if (t < 0.3F || t > 1.9F) continue;
                        float ux = sole[f][0] - joint[0], uz = sole[f][2] - joint[2];
                        const float stride = std::sqrt(ux * ux + uz * uz);
                        if (stride < 12.0F * unit) continue;
                        ux /= stride, uz /= stride;
                        if ((rx * ux + rz * uz) / rl < 0.1F) continue;
                        const float dx = above[0] + (x[0] - above[0]) * t - at[0], dz = above[2] + (x[2] - above[2]) * t - at[2];
                        const float across = (dx * uz - dz * ux) / (20.0F * unit);
                        if (across * across >= 1.0F) continue;
                        const float want = 7.0F * unit * std::sqrt(1.0F - across * across), ahead = dx * ux + dz * uz;
                        if (ahead >= want) continue;
                        const float k = std::fmin(1.0F, (stride / unit - 12.0F) / 10.0F) * (want - ahead) * (1.0F - lap) / (t > 0.5F ? t : 0.5F);
                        x[0] += ux * k, x[2] += uz * k;
                    }
                }
                /* feste Laenge, und der Mantel kippt nicht weiter als rund 44 (lebhaft 55) Grad aus seiner Haltung */
                V line = sub(x, a.now[up]);
                float l = len(line);
                if (l < 1e-5F || size < 1e-5F) {
                    x = hang;
                    break;
                }
                line = {line[0] / l, line[1] / l, line[2] / l};
                if (!rig.chain) {
                    const V u{way[0] / size, way[1] / size, way[2] / size};
                    const float c = dot(line, u);
                    if (c < least) {
                        V side = add(line, u, -c);
                        const float q = len(side);
                        if (q > 1e-5F) line = add({u[0] * least, u[1] * least, u[2] * least}, side, rise / q);
                        else line = u;
                    }
                }
                x = add(a.now[up], line, size);
            }
            a.now[i] = x;
        }
    }
#ifdef KH_MIX_TRACE
    { /* Test: wie weit steht der Stoff neben der Haltung der Bewegung (cm), und wie stark zittert das (Aenderung der Aenderung) */
        static std::unordered_map<const Actor *, std::array<V, 2>> was;
        V sum{0, 0, 0};
        float off = 0;
        for (std::size_t i = 1; i < n; ++i) { const V d = sub(a.now[i], aim[i]); sum = add(sum, d, 1.0F / (unit * static_cast<float>(n - 1))); off += len(d) / (unit * static_cast<float>(n - 1)); }
        auto &w = was[&a];
        const V shake = add(add(sum, w[0], -2.0F), w[1]);
        w[1] = w[0], w[0] = sum;
        if (steps > 0) kh_log("Stoffmass %s %.2f %.2f %s", rig.chain ? "Kette" : "Mantel", static_cast<double>(off), static_cast<double>(len(shake)), m.name.c_str());
    }
#endif
#ifdef KH_COAT_TRACE
    if (!rig.chain) { /* Test: wie weit steht ein ausschreitendes Bein vor dem Stoff? */
        float worst = -99;
        int where = 0;
        for (int side = 0; side < 2; ++side)
            for (int k = 2; k < 10; ++k) {
                const V *const l = &leg[side * 3];
                const V on = add(l[1], sub(l[2], l[1]), static_cast<float>(k) / 10.0F);
                float ux = on[0] - l[0][0], uz = on[2] - l[0][2];
                const float s = std::sqrt(ux * ux + uz * uz);
                if (s < 12.0F * unit) continue;
                ux /= s, uz /= s;
                float front = -1e9F;
                for (std::size_t i = 1; i < n; ++i) {
                    const Point &p = rig.points[i];
                    if (p.child >= 0 && p.depth >= 2) {
                        const V a0 = a.now[i], b0 = a.now[static_cast<std::size_t>(p.child)];
                        if (a0[1] < on[1] || b0[1] > on[1]) continue;
                        const V q = add(a0, sub(b0, a0), (a0[1] - on[1]) / (a0[1] - b0[1] + 1e-6F));
                        const float dx = q[0] - on[0], dz = q[2] - on[2];
                        if (std::fabs(dx * uz - dz * ux) < 14.0F * unit) front = std::fmax(front, dx * ux + dz * uz);
                    }
                }
                if (front > -1e8F && -front / unit > worst) worst = -front / unit, where = k + 10 * side + (l[2][1] > hips[1] - 45.0F * unit ? 100 : 0);
            }
        kh_log("Mantel %s %u +%d%s: Bein %.0f cm vor dem Stoff, Stelle %d", m.name.c_str(), static_cast<unsigned>(now), steps, fresh ? " neu" : "", static_cast<double>(worst), where);
    }
#endif
    /* die Haut an die Punkte */
    static std::vector<Mat> turn;
    turn.assign(n, kIdentity);
    for (std::size_t i = 1; i < n; ++i) {
        const Point &p = rig.points[i];
        if (p.child >= 0) {
            const auto c = static_cast<std::size_t>(p.child);
            turn[i] = turned(pose[i], a.now[i], sub(pose[c], pose[i]), sub(a.now[c], a.now[i]));
        } else {
            const auto u = static_cast<std::size_t>(p.parent);
            turn[i] = turned(pose[i], a.now[i], sub(pose[i], pose[u]), sub(a.now[i], a.now[u]));
        }
        const Mat view = mul(drawn_camera, mul(turn[i], back));
        for (const int j : p.joints) skin[static_cast<std::size_t>(j)] = mul(view, skin[static_cast<std::size_t>(j)]);
    }
    /* Was vom Bein noch durch den Stoff kaeme, rueckt entlang des Sehstrahls nach hinten: im Bild bleibt es am selben Ort, aber der
     * Mantel davor verdeckt es. Nur Beine auf der Seite der Kamera, und nie so weit, dass der Boden sie verdeckt. */
    if (!rig.chain) {
        const V cam = point(back, {0, 0, 0});
        float cx = cam[0] - hips[0], cz = cam[2] - hips[2];
        const float cl = std::sqrt(cx * cx + cz * cz);
        float floor = sole[0][1], shift[6]{};
        for (const V &q : sole) floor = std::fmin(floor, q[1]);
        if (cl > 1e-5F) cx /= cl, cz /= cl;
        for (int i = 0; i < 6; ++i) {
            const V &from = leg[i], &to = i % 3 == 2 ? sole[i / 3 * 3] : leg[i + 1];
            const float near = ((from[0] + to[0]) * 0.5F - hips[0]) * cx + ((from[2] + to[2]) * 0.5F - hips[2]) * cz;
            float low = std::fmin(from[1], to[1]);
            if (i % 3 == 2) low = std::fmin(low, sole[i / 3 * 3 + 2][1]);
            static const float most[3] = {18.0F, 24.0F, 32.0F};
            shift[i] = most[i % 3] * unit * smooth((near / unit + 5.0F) / 9.0F);
            shift[i] = std::fmin(shift[i], std::fmax(0.0F, low - floor - 2.0F * unit));
        }
        for (const auto &l : rig.limbs) {
            const float far = shift[l[1]];
            const V at = point(drawn_camera, leg[l[1]]);
            const float d = len(at);
            if (far <= 0 || d < 40.0F * unit) continue;
            Mat &s = skin[static_cast<std::size_t>(l[0])];
            for (int k = 0; k < 16; ++k) if (k % 4 != 3) s[static_cast<std::size_t>(k)] *= 1.0F + far / d;
        }
    }
    kh_sway_ticks += svcGetSystemTick() - began;
}

/* Festhalten an einer Kante: das Spiel setzt Roxas in einem Bild an die Wand. Die Figur gleitet aus ihrer letzten Lage dorthin
 * (climb.c meldet den Griff); Stelle und Haltung des Spiels gelten sofort. */
extern "C" { volatile unsigned kh_ledge_grabbed; }
enum { GLIDE = 20 }; /* VBlanks */
static V slide(const V &from, const V &to, unsigned age)
{
    const float x = age >= GLIDE ? 0.0F : 1.0F - (float)age / GLIDE, left = x * x * (3.0F - 2.0F * x);
    return {(from[0] - to[0]) * left, (from[1] - to[1]) * left, (from[2] - to[2]) * left};
}

/* Roxas dreht sich beim Spielen nicht schlagartig, sondern in ein paar Bildern, und legt sich beim Laufen in die Kurve
 * (optionen.txt: weiche_bewegungen). Nur das Bild: Richtung und Treffer rechnet das Spiel wie bisher. */
extern "C" { float kh_roxas_spot[3]; volatile u32 kh_roxas_seen; void khdays_g3d_matrices(float position[16], float vector[16], float projection[16]); }
/* Wo Roxas im Bild steht (Fuesse, Kopfhoehe; DS-Bildpunkte): fuer das Heillicht am Portal (hud.c) */
static void spot(const Mat &base)
{
    float position[16], vector[16], p[16], y[2], x = 0;
    khdays_g3d_matrices(position, vector, p);
    for (int k = 0; k < 2; ++k) {
        const V at = point(drawn_camera, [&] { V w = point(inverse(drawn_camera), V{base[12], base[13], base[14]}); w[1] += k ? 1.7F : 0.0F; return w; }());
        const float cx = p[0] * at[0] + p[4] * at[1] + p[8] * at[2] + p[12], cy = p[1] * at[0] + p[5] * at[1] + p[9] * at[2] + p[13],
                    cw = p[3] * at[0] + p[7] * at[1] + p[11] * at[2] + p[15];
        if (!(cw > 0.01F)) return;
        if (k == 0) x = 128.0F + cx / cw * 128.0F;
        y[k] = 96.0F - cy / cw * 96.0F;
    }
    kh_roxas_spot[0] = x, kh_roxas_spot[1] = y[0], kh_roxas_spot[2] = y[1];
    kh_roxas_seen = khdays_events_vblank_count();
}

/* Das Breitbild zeigt seitlich 88 Grad: am Rand zieht die Perspektive Figuren bis zu 39 % in die Breite. Jede Figur wird darum um
 * ihren Standpunkt so weit schmaler, wie sie dort zu breit waere; was sie traegt (dasselbe Objekt), geht um denselben Punkt mit.
 * Nur ganze Figuren: in Nahaufnahmen liegt der Standpunkt ausserhalb des Bildes oder dicht an der Kamera, und die Figur schrumpfte
 * und rutschte, waehrend sie sich bewegt. */
extern "C" uint32_t kh_skin_round(void);
void kh_upright(const float *proj, const Mat &root, float out[16])
{
    static struct { const void *object; u32 round; float x, k; } seen[16];
    static unsigned next;
    const u32 round = kh_skin_round();
    for (int i = 0; i < 16; ++i) out[i] = proj[i];
    if (proj[0] <= 0.0F || proj[11] == 0.0F) return; /* keine Perspektive */
    float x = 0, k = 0;
    bool known = false;
    for (const auto &s : seen)
        if (drawn_object != nullptr && s.object == drawn_object && s.round == round) x = s.x, k = s.k, known = true;
    if (!known) {
        const float cx = proj[0] * root[12] + proj[4] * root[13] + proj[8] * root[14] + proj[12],
                    cw = proj[3] * root[12] + proj[7] * root[13] + proj[11] * root[14] + proj[15];
        if (cw > 0.05F) {
            x = cx / cw;
            /* cw ist der Abstand in Metern: bis 3 m nichts, ab 5 m ganz; seitlich bis zum Bildrand, dann wieder weniger */
            const float off = std::fabs(x);
            k = smooth((cw - 3.0F) / 2.0F) * smooth((1.6F - off) / 0.5F);
        }
        seen[next++ % 16U] = {drawn_object, round, x, k};
    }
    if (k <= 0) return;
    const float t = x / proj[0], s = 1.0F - k * (1.0F - 1.0F / std::sqrt(1.0F + t * t));
    for (int i = 0; i < 16; i += 4) out[i] = s * proj[i] + (1.0F - s) * x * proj[i + 3];
}

/* Gerade eine Kante gegriffen: dann blendet auch die Haltung ueber, obwohl Roxas in der Luft ist */
bool kh_ledge_fresh()
{
    static unsigned grab;
    static u32 since;
    if (grab != kh_ledge_grabbed) grab = kh_ledge_grabbed, since = khdays_events_vblank_count();
    return grab != 0U && khdays_events_vblank_count() - since < GLIDE;
}

bool kh_lean(const Mat &base, float realtime, bool air, Mat &out)
{
    if (drawn_object != nullptr && drawn_has_camera) spot(base);
    static struct { const void *who; u32 seen; float yaw, late, lean, pace; V at; } s;
    static struct { unsigned grab; u32 since; V from; bool on; } g;
    if (drawn_object == nullptr || !drawn_has_camera || (LoadGlobalU16At0() & 4) != 0) return false;
    const Mat back = inverse(drawn_camera), root = mul(back, base);
    const V at{root[12], root[13], root[14]};
    const float yaw = std::atan2(root[8], root[10]), moved = len(sub(at, s.at));
    const u32 now = khdays_events_vblank_count();
    if (!std::isfinite(yaw)) return false;
    if (s.who != drawn_object || now - s.seen > 20U) {
        s = {drawn_object, now, yaw, 0, 0, 0, at};
        return false;
    }
    const float pi = 3.14159265F, frames = realtime < 0 ? 0 : realtime > 4 ? 4 : realtime;
    if (g.grab != kh_ledge_grabbed) {
        g = {kh_ledge_grabbed, now, s.at, true};
    }
    if (g.on && now - g.since >= GLIDE) g.on = false;
    V off{0, 0, 0};
    if (g.on) off = slide(g.from, at, now - g.since);
    float turn = yaw - s.yaw;
    turn = turn > pi ? turn - 2 * pi : turn < -pi ? turn + 2 * pi : turn;
    s.late = (s.late - turn) * std::pow(0.62F, frames);
    s.late = s.late > 2.6F ? 2.6F : s.late < -2.6F ? -2.6F : s.late;
    if (frames > 0) {
        /* pace: das Lauftempo, langsam vergessen; aus dem Stand gibt es keine Schraeglage */
        const float speed = moved / frames;
        s.pace = std::fmax(s.pace * 0.995F, std::fmin(speed, s.pace * 1.5F + 0.01F));
        float want = s.pace > 0 ? turn / frames * 3.2F * std::fmin(1.0F, speed / s.pace) : 0;
        want = want > 0.2F ? 0.2F : want < -0.2F ? -0.2F : want;
        s.lean += (want - s.lean) * (1.0F - std::pow(0.86F, frames));
    }
    if (air) s.lean = s.pace = 0; /* in der Luft wie im Spiel, nur der Griff an die Kante ist weich */
    if (air && !g.on) s.late = 0;
    s.yaw = yaw, s.at = at, s.seen = now;
    if (!g.on && std::fabs(s.late) < 0.004F && std::fabs(s.lean) < 0.004F) return false;
    const float cy = std::cos(s.late), sy = std::sin(s.late), cl = std::cos(s.lean), sl = std::sin(s.lean);
    const V up{0, 1, 0}, to{std::cos(yaw) * sl, cl, -std::sin(yaw) * sl}; /* der Kopf zur Innenseite */
    Mat spin = kIdentity;
    spin[0] = cy, spin[2] = -sy, spin[8] = sy, spin[10] = cy;
    const V foot = vec(spin, at);
    spin[12] = at[0] - foot[0], spin[13] = at[1] - foot[1], spin[14] = at[2] - foot[2];
    Mat whole = mul(turned(at, at, up, to), mul(spin, back));
    if (g.on) {
        Mat move = kIdentity;
        move[12] = off[0], move[13] = off[1], move[14] = off[2];
        whole = mul(move, whole);
    }
    out = mul(drawn_camera, whole);
    return true;
}

} // namespace khdays::model_parts
