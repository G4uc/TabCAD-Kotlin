// The bridge between Kotlin (Native.kt) and the C++ core.
#include "core/sketch/Freehand.h"
#include "core/sketch/Trace.h"
#include "render/View.h"
#include <EGL/egl.h>
#include <Standard_Failure.hxx>
#include <algorithm>
#include <android/bitmap.h>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <jni.h>
#include <string>
#include <unistd.h>
#include <zlib.h>

using namespace tabcad;

#define FN(ret, name) extern "C" JNIEXPORT ret JNICALL Java_io_github_g4uc_tabcad_kt_Native_##name

namespace {
constexpr size_t kMaxFile = size_t(200) << 20;

// A sketch on its way from the part to the view
struct OpenSketch {
    std::shared_ptr<SketchEditor> editor;
    gp_Ax3 plane;
};

Document& doc(jlong h) { return *reinterpret_cast<Document*>(h); }
View& view(jlong h) { return *reinterpret_cast<View*>(h); }

// Runs `f`; an exception from the geometry kernel becomes a message instead of a crash.
template <class F> std::string guarded(F f) {
    try {
        return f();
    } catch (const Standard_Failure&) {
        return "The geometry kernel could not do this.";
    } catch (const std::bad_alloc&) {
        return "There is not enough memory for this.";
    } catch (const std::exception&) {
        return "This did not work.";
    }
}
// The pixels of a bitmap, which Android keeps multiplied with how opaque they are
bool pixelsOf(JNIEnv* env, jobject bitmap, int& width, int& height, std::vector<std::uint8_t>& rgba) {
    AndroidBitmapInfo about{};
    void* from = nullptr;
    if (AndroidBitmap_getInfo(env, bitmap, &about) != ANDROID_BITMAP_RESULT_SUCCESS || about.format != ANDROID_BITMAP_FORMAT_RGBA_8888) return false;
    if (AndroidBitmap_lockPixels(env, bitmap, &from) != ANDROID_BITMAP_RESULT_SUCCESS || !from) return false;
    width = int(about.width);
    height = int(about.height);
    try { rgba.resize(size_t(about.width) * about.height * 4); } catch (const std::bad_alloc&) { AndroidBitmap_unlockPixels(env, bitmap); return false; }
    for (size_t y = 0; y < about.height; ++y) {
        const auto* p = static_cast<const std::uint8_t*>(from) + y * about.stride;
        auto* to = &rgba[y * about.width * 4];
        for (size_t x = 0; x < about.width; ++x, p += 4, to += 4) {
            const int a = p[3];
            for (int k = 0; k < 3; ++k) to[k] = a == 255 || a == 0 ? p[k] : std::uint8_t(std::min(255, (p[k] * 255 + a / 2) / a));
            to[3] = std::uint8_t(a);
        }
    }
    AndroidBitmap_unlockPixels(env, bitmap);
    return true;
}
std::vector<std::uint32_t> idList(JNIEnv* env, jintArray a) {
    std::vector<std::uint32_t> v(size_t(env->GetArrayLength(a)));
    env->GetIntArrayRegion(a, 0, jsize(v.size()), reinterpret_cast<jint*>(v.data()));
    return v;
}
// Text can come from a damaged file, so nothing is assumed about it.
jstring text(JNIEnv* env, const std::string& s) {
    std::vector<jchar> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        std::uint32_t u = more <= 0 ? c : c & (0x3F >> more);
        bool ok = more >= 0 && i + size_t(std::max(more, 0)) < s.size();
        for (int k = 1; ok && k <= more; ++k) { const unsigned char n = static_cast<unsigned char>(s[i + size_t(k)]); ok = (n & 0xC0) == 0x80; u = u << 6 | (n & 0x3F); }
        if (!ok || u == 0 || (u >= 0xD800 && u < 0xE000) || u > 0x10FFFF) { out.push_back(0xFFFD); ++i; continue; }
        if (u >= 0x10000) { u -= 0x10000; out.push_back(jchar(0xD800 + (u >> 10))); out.push_back(jchar(0xDC00 + (u & 0x3FF))); } else out.push_back(jchar(u));
        i += size_t(more) + 1;
    }
    const jchar none = 0;
    return env->NewString(out.empty() ? &none : out.data(), jsize(out.size()));
}
jstring message(JNIEnv* env, const std::string& s) { return s.empty() ? nullptr : text(env, s); }
std::string str(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    const std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return out;
}
jobjectArray strings(JNIEnv* env, const std::vector<std::string>& l) {
    jobjectArray a = env->NewObjectArray(jsize(l.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < l.size(); ++i) {
        jstring s = text(env, l[i]);
        env->SetObjectArrayElement(a, jsize(i), s);
        env->DeleteLocalRef(s);
    }
    return a;
}
void put(JNIEnv* env, jobjectArray out, const std::string& s) { env->SetObjectArrayElement(out, 0, text(env, s)); }
template <class T> jintArray ints(JNIEnv* env, const std::vector<T>& v) {
    static_assert(sizeof(T) == sizeof(jint));
    jintArray a = env->NewIntArray(jsize(v.size()));
    env->SetIntArrayRegion(a, 0, jsize(v.size()), reinterpret_cast<const jint*>(v.data()));
    return a;
}

// Works for files and for the pipes that cloud storage uses.
bool readAll(int fd, std::string& out, std::string& error) {
    char buffer[65536];
    for (;;) {
        const ssize_t n = ::read(fd, buffer, sizeof buffer);
        if (n == 0) return true;
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { error = "The file could not be read."; return false; }
        if (out.size() + size_t(n) > kMaxFile) { error = "The file is larger than 200 MB."; return false; }
        out.append(buffer, size_t(n));
    }
}
bool writeAll(int fd, const std::string& data) {
    for (size_t done = 0; done < data.size();) {
        const ssize_t n = ::write(fd, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += size_t(n);
    }
    (void)!::ftruncate(fd, off_t(data.size())); // a longer old file must not keep its end; pipes refuse this
    return ::fsync(fd) == 0 || errno == EINVAL || errno == EROFS || errno == ENOTSUP;
}
jlong checksum(const std::string& d) {
    return jlong(crc32(0, reinterpret_cast<const Bytef*>(d.data()), uInt(d.size()))) << 31 ^ jlong(d.size());
}
jlong create(std::unique_ptr<Document> (*make)()) {
    std::unique_ptr<Document> d;
    guarded([&] { d = make(); return std::string(); });
    return jlong(d.release());
}
jlong opened(JNIEnv* env, Document& d, const std::string& error, const std::string& drawing, jobjectArray out) {
    Sketch s;
    if (error.empty() && Sketch::read(drawing, s)) return jlong(new OpenSketch{std::make_shared<SketchEditor>(std::move(s), d.parameters()), d.sketchPlane()});
    if (d.sketching()) d.cancelSketch();
    put(env, out, error.empty() ? "The sketch is damaged." : error);
    return 0;
}
} // namespace

// ---- parts; all of these run on one thread ------------------------------------

FN(jlong, newFile)(JNIEnv*, jobject) { return create(&Document::empty); }

// Returns 0 and puts the reason into error[0] when the file cannot be opened.
FN(jlong, open)(JNIEnv* env, jobject, jint fd, jobjectArray error) {
    std::unique_ptr<Document> d;
    const std::string e = guarded([&] {
        std::string data, why;
        if (readAll(fd, data, why)) d = Document::open(data, why);
        return why;
    });
    if (e.empty() && d) return jlong(d.release());
    put(env, error, e.empty() ? "The file cannot be opened." : e);
    return 0;
}
FN(void, free)(JNIEnv*, jobject, jlong h) { delete reinterpret_cast<Document*>(h); }

// kind: 0 = .tabcad, 1 = STL, 2 = whichever keeps the whole part, 3 = 3MF, 4 = OBJ, 5 = DXF of the drawing, 6 = CSV of the parts.
// Returns a checksum, or 0 on failure.
FN(jlong, write)(JNIEnv*, jobject, jlong h, jint fd, jint kind, jint quality) {
    jlong sum = 0;
    guarded([&] {
        const auto q = Quality(std::clamp(int(quality), 0, 2));
        std::string data;
        switch (kind) {
        case 0: data = doc(h).save(); break;
        case 1: data = doc(h).exportMesh(MeshFormat::Stl, q); break;
        case 3: data = doc(h).exportMesh(MeshFormat::ThreeMf, q); break;
        case 4: data = doc(h).exportMesh(MeshFormat::Obj, q); break;
        case 5: if (doc(h).hasDrawing()) data = dxf(doc(h).plot(false)); break;
        case 6: data = doc(h).partsCsv(); break;
        default: data = doc(h).backup();
        }
        if (!data.empty() && writeAll(fd, data)) sum = checksum(data);
        return std::string();
    });
    return sum;
}
FN(jlong, checksum)(JNIEnv*, jobject, jint fd) {
    std::string data, error;
    return readAll(fd, data, error) ? checksum(data) : 0;
}

FN(jstring, apply)(JNIEnv* env, jobject, jlong h, jint step, jstring spec, jint revision, jboolean preview) {
    const std::string s = str(env, spec);
    return message(env, guarded([&] { return doc(h).apply(step, s, revision, preview); }));
}
// A picture for a step of the kind "canvas"
FN(jstring, offerPicture)(JNIEnv* env, jobject, jlong h, jobject bitmap) {
    return message(env, guarded([&]() -> std::string {
        int w = 0, high = 0;
        std::vector<std::uint8_t> rgba;
        return pixelsOf(env, bitmap, w, high, rgba) ? doc(h).offerPicture(w, high, std::move(rgba)) : "This picture cannot be used.";
    }));
}
// The bodies of another file, for a step of the kind "insert"
FN(jstring, offer)(JNIEnv* env, jobject, jlong h, jint fd, jstring name, jdoubleArray beside) {
    const std::string called = str(env, name);
    jdouble x = 0;
    const std::string e = guarded([&] {
        std::string data, why;
        if (!readAll(fd, data, why)) return why.empty() ? std::string("The file cannot be opened.") : why;
        return doc(h).offer(data, called, x);
    });
    if (e.empty()) env->SetDoubleArrayRegion(beside, 0, 1, &x);
    return message(env, e);
}
// The shapes of an SVG file, for a step of the kind "svg", their width and height in millimetres, and 1 when texts were left out
FN(jstring, offerSvg)(JNIEnv* env, jobject, jlong h, jbyteArray file, jstring name, jdoubleArray size) {
    std::string s(size_t(env->GetArrayLength(file)), '\0');
    env->GetByteArrayRegion(file, 0, jsize(s.size()), reinterpret_cast<jbyte*>(s.data()));
    const std::string called = str(env, name);
    Dot is;
    bool texts = false;
    const std::string error = guarded([&] { return doc(h).offerSvg(s, called, is, &texts); });
    const double v[3] = {is.x, is.y, double(texts)};
    env->SetDoubleArrayRegion(size, 0, 3, v);
    return message(env, error);
}
FN(void, withdraw)(JNIEnv*, jobject, jlong h) { doc(h).withdraw(); }
FN(jboolean, works)(JNIEnv* env, jobject, jlong h, jint step, jstring spec, jint revision) {
    const std::string s = str(env, spec);
    bool ok = false;
    guarded([&] { ok = doc(h).works(step, s, revision); return std::string(); });
    return ok;
}
FN(jdoubleArray, shellLimits)(JNIEnv* env, jobject, jlong h, jint step) {
    std::vector<double> v;
    guarded([&] { v = doc(h).shellLimits(step); return std::string(); });
    jdoubleArray a = env->NewDoubleArray(jsize(v.size()));
    if (a) env->SetDoubleArrayRegion(a, 0, jsize(v.size()), v.data());
    return a;
}
FN(jstring, pulled)(JNIEnv* env, jobject, jlong h, jint step, jstring spec, jint revision) {
    const std::string s = str(env, spec);
    return message(env, guarded([&] { return doc(h).pulled(step, s, revision); }));
}
FN(void, endPreview)(JNIEnv*, jobject, jlong h) { doc(h).endPreview(); }
FN(jstring, edit)(JNIEnv* env, jobject, jlong h, jint step) { return message(env, guarded([&] { return doc(h).edit(step); })); }
FN(void, endEdit)(JNIEnv*, jobject, jlong h) { guarded([&] { doc(h).endEdit(); return std::string(); }); }
FN(jstring, describe)(JNIEnv* env, jobject, jlong h, jint step) { return text(env, guarded([&] { return doc(h).describe(step); })); }

// what: 0 go to step, 1 undo, 2 redo, 3 delete, 4 suppress, 5 bring back, 6 show, 7 hide, 8 make a sketch of an SVG
FN(jstring, history)(JNIEnv* env, jobject, jlong h, jint what, jint step) {
    return message(env, guarded([&]() -> std::string {
        Document& d = doc(h);
        switch (what) {
        case 0: return d.goTo(step);
        case 1: return d.undo();
        case 2: return d.redo();
        case 3: return d.remove(step);
        case 4: case 5: return d.suppress(step, what == 4);
        case 8: return d.loosen(step);
        default: return d.show(step, what == 6);
        }
    }));
}
// kind, suppressed, visible, error, label of every step, separated by tabs
FN(jobjectArray, steps)(JNIEnv* env, jobject, jlong h) {
    std::vector<std::string> l;
    if (!doc(h).meshOnly()) for (size_t i = 0; i < doc(h).steps().size(); ++i) {
        const Step& s = *doc(h).steps()[i];
        l.push_back(s.feature->kind + (s.feature->suppressed ? "\t1" : "\t0") + (doc(h).visible(int(i)) ? "\t1\t" : "\t0\t") + s.error + "\t" + doc(h).title(int(i)));
    }
    return strings(env, l);
}
// kind, id, depth, visible, step, paint and name of every line in the browser, separated by tabs
FN(jobjectArray, browser)(JNIEnv* env, jobject, jlong h) {
    std::vector<std::string> l;
    for (const auto& e : doc(h).browser()) l.push_back(e.kind + "\t" + e.id + "\t" + std::to_string(e.depth) + (e.visible ? "\t1\t" : "\t0\t") + std::to_string(e.step) + "\t" + e.paint + "\t" + e.name);
    return strings(env, l);
}
FN(jstring, render)(JNIEnv* env, jobject, jlong h, jstring command) {
    const std::string c = str(env, command);
    return message(env, guarded([&] { return doc(h).render(c); }));
}
// backdrop, light, brightness and whether there is a floor
FN(jfloatArray, studio)(JNIEnv* env, jobject, jlong h) {
    const StudioLook s = doc(h).studio();
    const float v[] = {float(int(s.backdrop)), s.light, s.bright, s.floor ? 1.f : 0.f};
    jfloatArray a = env->NewFloatArray(4);
    env->SetFloatArrayRegion(a, 0, 4, v);
    return a;
}
FN(jobjectArray, bodiesOf)(JNIEnv* env, jobject, jlong h, jintArray ids) { return strings(env, doc(h).bodiesOf(idList(env, ids))); }
FN(jstring, arrange)(JNIEnv* env, jobject, jlong h, jstring command) {
    const std::string c = str(env, command);
    return message(env, guarded([&] { return doc(h).arrange(c); }));
}
// Assemblies, see Document.h
FN(jobjectArray, joints)(JNIEnv* env, jobject, jlong h) {
    std::vector<std::string> l;
    guarded([&] { l = doc(h).joints(); return std::string(); });
    return strings(env, l);
}
FN(jstring, drive)(JNIEnv* env, jobject, jlong h, jint step, jstring values, jint revision, jboolean preview, jobjectArray reached) {
    const std::string v = str(env, values);
    std::string at;
    const std::string e = guarded([&] { return doc(h).drive(step, v, revision, preview, at); });
    if (e.empty()) put(env, reached, at);
    return message(env, e);
}
FN(jstring, link)(JNIEnv* env, jobject, jlong h, jint first, jint second, jstring a, jstring b) {
    const std::string x = str(env, a), y = str(env, b);
    return message(env, guarded([&] { return doc(h).link(first, second, x, y); }));
}
FN(jobjectArray, interference)(JNIEnv* env, jobject, jlong h) {
    std::vector<std::string> l;
    guarded([&] { l = doc(h).interference(); return std::string(); });
    return strings(env, l);
}
FN(jobjectArray, partsList)(JNIEnv* env, jobject, jlong h) {
    std::vector<std::string> l;
    guarded([&] { l = doc(h).partsList(); return std::string(); });
    return strings(env, l);
}
FN(void, explode)(JNIEnv*, jobject, jlong h, jdouble factor) { guarded([&] { doc(h).explode(factor); return std::string(); }); }
// The arrows of the command: x, y, z and the direction of each one, or nothing
FN(jdoubleArray, pull)(JNIEnv* env, jobject, jlong h) {
    if (doc(h).meshOnly() || doc(h).pulls().empty()) return nullptr;
    std::vector<double> v;
    for (const auto& p : doc(h).pulls()) { const gp_Pnt at = p.Location(); const gp_Dir way = p.Direction(); v.insert(v.end(), {at.X(), at.Y(), at.Z(), way.X(), way.Y(), way.Z()}); }
    jdoubleArray a = env->NewDoubleArray(jsize(v.size()));
    if (a) env->SetDoubleArrayRegion(a, 0, jsize(v.size()), v.data());
    return a;
}
// The outward direction of a flat face and its place along it, or nothing
static jfloatArray planeRow(JNIEnv* env, const gp_Dir& up, double at) {
    const float v[] = {float(up.X()), float(up.Y()), float(up.Z()), float(at)};
    jfloatArray a = env->NewFloatArray(4);
    if (a) env->SetFloatArrayRegion(a, 0, 4, v);
    return a;
}
FN(jfloatArray, facePlane)(JNIEnv* env, jobject, jlong h, jint id, jint revision) {
    gp_Dir up;
    double at = 0;
    return doc(h).facePlane(std::uint32_t(id), revision, up, at) ? planeRow(env, up, at) : nullptr;
}
FN(jfloatArray, stepPlane)(JNIEnv* env, jobject, jlong h, jint step) {
    gp_Dir up;
    double at = 0;
    return doc(h).stepPlane(step, up, at) ? planeRow(env, up, at) : nullptr;
}
// Rows of a label and a value, titles without a value, and lines to draw as "@" with six numbers
FN(jobjectArray, measure)(JNIEnv* env, jobject, jlong h, jintArray ids, jint revision) {
    std::vector<std::string> l;
    const std::vector<std::uint32_t> picked = idList(env, ids);
    const Measured m = doc(h).measured(picked, revision);
    for (const auto& [label, value] : m.rows) l.push_back(label + "\t" + value);
    for (const auto& [a, b] : m.lines) {
        char t[200];
        std::snprintf(t, sizeof t, "@\t%.6f %.6f %.6f %.6f %.6f %.6f", a.X(), a.Y(), a.Z(), b.X(), b.Y(), b.Z());
        l.push_back(t);
    }
    return strings(env, l);
}
// step, mesh only, has a body, undo, redo, sketch areas in the view
FN(jintArray, state)(JNIEnv* env, jobject, jlong h) {
    const Document& d = doc(h);
    return ints(env, std::vector<jint>{d.step(), d.meshOnly(), !d.noBody(), !d.meshOnly() && d.canUndo(), !d.meshOnly() && d.canRedo(), d.areas(), d.hasDrawing()});
}
// triangles, open edges, volume, size in x, y and z
FN(jdoubleArray, printCheck)(JNIEnv* env, jobject, jlong h, jint quality) {
    double v[6] = {};
    guarded([&] {
        const PrintCheck c = doc(h).printCheck(Quality(std::clamp(int(quality), 0, 2)));
        v[0] = c.triangles; v[1] = c.open; v[2] = c.volume;
        std::copy_n(c.size, 3, v + 3);
        return std::string();
    });
    jdoubleArray a = env->NewDoubleArray(6);
    if (a) env->SetDoubleArrayRegion(a, 0, 6, v);
    return a;
}

// ---- the 2D drawing ----------------------------------------------------------------------

FN(jstring, draw)(JNIEnv* env, jobject, jlong h, jstring command) {
    const std::string c = str(env, command);
    return message(env, guarded([&] { return doc(h).draw(c); }));
}
// The paper: width, height, scale, picked edges, chosen view and dimension; then
//   0, pen, filled, count, x, y ...     a line
//   1, pen, x, y, height, angle, align  a text, in words[0] one on each line
//   2, dimension, id, left, bottom, right, top
// words[1] is the drawing as it is stored. Nothing at all when there is no drawing.
FN(jfloatArray, plot)(JNIEnv* env, jobject, jlong h, jboolean chosen, jobjectArray words) {
    std::vector<float> out;
    std::string texts, settings;
    guarded([&] {
        const Drawing* d = doc(h).drawing();
        if (!d) return std::string();
        const Plot p = doc(h).plot(chosen);
        const Chosen& c = doc(h).chosen();
        settings = d->text();
        const auto put = [&](std::initializer_list<double> l) { for (double v : l) out.push_back(float(v)); };
        put({p.size.x, p.size.y, p.scale, double(c.edges.size()), double(c.view), double(c.dimension)});
        for (const auto& l : p.lines) {
            put({0, double(l.pen), double(l.filled), double(l.points.size())});
            for (Dot q : l.points) put({q.x, q.y});
        }
        for (const auto& t : p.texts) { put({1, double(t.pen), t.at.x, t.at.y, t.height, t.angle, double(t.align)}); texts += t.text + "\n"; }
        for (const auto& b : p.boxes) put({2, double(b.dimension), double(b.id), b.min.x, b.min.y, b.max.x, b.max.y});
        return std::string();
    });
    env->SetObjectArrayElement(words, 0, text(env, texts));
    env->SetObjectArrayElement(words, 1, text(env, settings));
    jfloatArray a = env->NewFloatArray(jsize(out.size()));
    if (a) env->SetFloatArrayRegion(a, 0, jsize(out.size()), out.data());
    return a;
}
// The edge that a tap at this place of the paper would take: x, y ..., or nothing
FN(jfloatArray, edgeNear)(JNIEnv* env, jobject, jlong h, jfloat x, jfloat y, jfloat reach) {
    std::vector<float> out;
    guarded([&] { for (Dot q : doc(h).edgeNear({x, y}, reach)) { out.push_back(float(q.x)); out.push_back(float(q.y)); } return std::string(); });
    if (out.empty()) return nullptr;
    jfloatArray a = env->NewFloatArray(jsize(out.size()));
    if (a) env->SetFloatArrayRegion(a, 0, jsize(out.size()), out.data());
    return a;
}
// name, expression, and the value or "!" and the reason, for every parameter
FN(jobjectArray, parameters)(JNIEnv* env, jobject, jlong h) {
    std::vector<std::string> l;
    if (!doc(h).meshOnly()) for (const auto& p : doc(h).parameters().items) {
        const Value v = doc(h).parameters().value(p.text);
        char b[40];
        std::snprintf(b, sizeof b, "%.6g", v.number);
        l.insert(l.end(), {p.name, p.text, v.ok() ? b : "!" + v.error});
    }
    return strings(env, l);
}
FN(jstring, setParameter)(JNIEnv* env, jobject, jlong h, jint index, jstring name, jstring expression) {
    const std::string n = str(env, name), e = str(env, expression);
    return message(env, guarded([&] { return doc(h).setParameter(index, n, e); }));
}
FN(jstring, removeParameter)(JNIEnv* env, jobject, jlong h, jint index) { return message(env, guarded([&] { return doc(h).removeParameter(index); })); }
FN(jdouble, evaluate)(JNIEnv* env, jobject, jlong h, jstring expression) { // not a number when it is wrong
    if (doc(h).meshOnly()) return std::nan("");
    const Value v = doc(h).parameters().value(str(env, expression));
    return v.ok() ? v.number : std::nan("");
}

FN(jstring, setActive)(JNIEnv* env, jobject, jlong h, jboolean active) {
    return message(env, guarded([&] { doc(h).setActive(active); return std::string(); }));
}
FN(jboolean, timelineSaved)(JNIEnv*, jobject, jlong h) { return doc(h).timelineSaved(); }
FN(jboolean, isNative)(JNIEnv*, jobject, jlong h) { return doc(h).native(); }
FN(jstring, note)(JNIEnv* env, jobject, jlong h) { return text(env, doc(h).note()); }

// The view keeps this for itself, so a part can be closed at any time.
FN(jlong, scene)(JNIEnv*, jobject, jlong h) { return jlong(new std::shared_ptr<Scene>(doc(h).scene())); }

// Sketches. What the first two return belongs to viewOpenSketch(); 0 means that error[0] says why not.
FN(jlong, beginSketch)(JNIEnv* env, jobject, jlong h, jstring spec, jint revision, jobjectArray error) {
    std::string drawing;
    const std::string s = str(env, spec), e = guarded([&] { return doc(h).beginSketch(s, revision, drawing); });
    return opened(env, doc(h), e, drawing, error);
}
FN(jlong, editSketch)(JNIEnv* env, jobject, jlong h, jint step, jobjectArray error) {
    std::string drawing;
    const std::string e = guarded([&] { return doc(h).editSketch(step, drawing); });
    return opened(env, doc(h), e, drawing, error);
}
// Adds edges of the body to the drawing in io[0].
FN(jstring, project)(JNIEnv* env, jobject, jlong h, jintArray ids, jint revision, jobjectArray io) {
    const auto items = idList(env, ids);
    std::string drawing = str(env, jstring(env->GetObjectArrayElement(io, 0)));
    const std::string e = guarded([&] { return doc(h).project(items, revision, drawing); });
    if (e.empty()) put(env, io, drawing);
    return message(env, e);
}
FN(jstring, finishSketch)(JNIEnv* env, jobject, jlong h, jstring drawing) {
    const std::string s = str(env, drawing);
    return message(env, guarded([&] { return doc(h).finishSketch(s); }));
}
FN(void, draft)(JNIEnv* env, jobject, jlong h, jstring drawing) { doc(h).draft(str(env, drawing)); }
FN(void, cancelSketch)(JNIEnv*, jobject, jlong h) { guarded([&] { doc(h).cancelSketch(); return std::string(); }); }

// ---- the 3D view, UI thread ------------------------------------------------------

FN(jlong, viewCreate)(JNIEnv*, jobject) { return jlong(new View); }
FN(jint, viewShow)(JNIEnv*, jobject, jlong h, jlong scene) { // takes over what scene() returned
    std::unique_ptr<std::shared_ptr<Scene>> s(reinterpret_cast<std::shared_ptr<Scene>*>(scene));
    return jint(view(h).show(s ? *s : nullptr));
}
FN(jint, viewContentChanged)(JNIEnv*, jobject, jlong h) { return jint(view(h).contentChanged()); }
FN(jint, viewPreviewChanged)(JNIEnv* env, jobject, jlong h, jintArray failed) { return jint(view(h).previewChanged(idList(env, failed))); }
FN(jint, viewStyle)(JNIEnv* env, jobject, jlong h, jboolean dark, jboolean body, jboolean grid, jboolean endless, jboolean contrast, jintArray colors) {
    SceneStyle s{bool(dark), bool(body), bool(grid), bool(endless), bool(contrast)};
    jint c[6]; // as in OwnColors
    if (colors && env->GetArrayLength(colors) == 6) { env->GetIntArrayRegion(colors, 0, 6, c); s.own = {c[0], c[1], c[2], c[3], c[4], c[5]}; }
    return jint(view(h).setStyle(s));
}
FN(jint, viewStudio)(JNIEnv*, jobject, jlong h, jboolean on, jint backdrop, jfloat light, jfloat bright, jboolean floor) {
    return jint(view(h).setStudio({bool(on), Backdrop(std::clamp(int(backdrop), 0, int(Backdrop::Count) - 1)), light, bright, bool(floor)}));
}
FN(jint, viewSection)(JNIEnv*, jobject, jlong h, jboolean on, jfloat x, jfloat y, jfloat z, jfloat at) { return jint(view(h).setSection({bool(on), {x, y, z}, at})); }
FN(void, viewExtent)(JNIEnv* env, jobject, jlong h, jfloat x, jfloat y, jfloat z, jfloatArray out) {
    const auto [low, high] = view(h).extent({x, y, z});
    const float v[] = {low, high};
    env->SetFloatArrayRegion(out, 0, 2, v);
}
FN(jint, viewFit)(JNIEnv*, jobject, jlong h) { return jint(view(h).fit()); }
FN(jint, viewZoom)(JNIEnv*, jobject, jlong h, jfloat factor) { return jint(view(h).zoomBy(factor)); }
FN(jint, viewOrbit)(JNIEnv*, jobject, jlong h, jfloat dx, jfloat dy) { return jint(view(h).orbitBy({dx, dy})); }
FN(jint, viewAngles)(JNIEnv*, jobject, jlong h, jfloat yaw, jfloat pitch) { return jint(view(h).setAngles(yaw, pitch)); }
FN(jint, viewClearSelection)(JNIEnv*, jobject, jlong h) { return jint(view(h).clearSelection()); }
FN(jint, viewSelect)(JNIEnv* env, jobject, jlong h, jintArray ids, jintArray others) { return jint(view(h).select(idList(env, ids), idList(env, others))); }
FN(void, viewPenMode)(JNIEnv*, jobject, jlong h, jboolean on) { view(h).setPenMode(on); }
FN(void, viewHand)(JNIEnv*, jobject, jlong h, jboolean left) { view(h).setLeftHanded(left); }
FN(void, viewPickable)(JNIEnv*, jobject, jlong h, jint kinds, jboolean adding, jboolean boxes) { view(h).setPickable(unsigned(kinds)); view(h).setAdding(adding); view(h).setBoxes(boxes); }
FN(jboolean, viewBoxing)(JNIEnv*, jobject, jlong h) { return view(h).boxing(); }
FN(jint, viewTouch)(JNIEnv* env, jobject, jlong h, jint action, jint tool, jfloatArray xy, jint count, jboolean button, jboolean add, jfloat contact, jlong ms) {
    float c[20];
    count = std::min(count, 10);
    env->GetFloatArrayRegion(xy, 0, count * 2, c);
    std::vector<Vec2> points;
    for (int i = 0; i < count; ++i) points.push_back({c[i * 2], c[i * 2 + 1]});
    return jint(view(h).touch(Action(action), Tool(tool), points, {bool(button), bool(add), contact}, ms));
}
FN(jint, viewHover)(JNIEnv*, jobject, jlong h, jint tool, jfloat x, jfloat y, jboolean inRange, jboolean button, jlong ms) {
    return jint(view(h).hover(Tool(tool), {x, y}, inRange, button, ms));
}
FN(void, viewPenSeen)(JNIEnv*, jobject, jlong h, jlong ms) { view(h).penSeen(ms); }
FN(jint, viewLater)(JNIEnv*, jobject, jlong h, jlong ms) { return jint(view(h).later(ms)); }
FN(jint, viewLaterDelay)(JNIEnv*, jobject, jlong h) { return view(h).laterDelay(); }
FN(jint, viewHolding)(JNIEnv*, jobject, jlong h) { return view(h).holding(); }
FN(jintArray, viewSelection)(JNIEnv* env, jobject, jlong h) { return ints(env, view(h).selection()); }
FN(jint, viewRevision)(JNIEnv*, jobject, jlong h) { return view(h).selectionRevision(); }
// yaw, pitch, half height, target x y z, menu x y
// In: a point and a direction. Out: x and y in dp, dp for each millimetre in x and y, and for one that is seen from the side
FN(void, viewSee)(JNIEnv* env, jobject, jlong h, jdoubleArray line, jfloatArray out) {
    double d[6];
    env->GetDoubleArrayRegion(line, 0, 6, d);
    const auto s = view(h).see({float(d[0]), float(d[1]), float(d[2])}, {float(d[3]), float(d[4]), float(d[5])});
    const float v[5] = {s.at.x, s.at.y, s.step.x, s.step.y, s.scale};
    env->SetFloatArrayRegion(out, 0, 5, v);
}
FN(void, viewState)(JNIEnv* env, jobject, jlong h, jfloatArray out) {
    const Camera c = view(h).camera();
    const Vec2 m = view(h).menuAt();
    const float v[8] = {c.yaw, c.pitch, c.halfHeight, c.target.x, c.target.y, c.target.z, m.x, m.y};
    env->SetFloatArrayRegion(out, 0, 8, v);
}

// ---- the open sketch, UI thread ----------------------------------------------------

FN(jint, viewOpenSketch)(JNIEnv*, jobject, jlong h, jlong sketch, jboolean fingerDraws) {
    const std::unique_ptr<OpenSketch> s(reinterpret_cast<OpenSketch*>(sketch));
    return jint(view(h).openSketch(s->editor, s->plane, fingerDraws));
}
FN(jint, viewCloseSketch)(JNIEnv*, jobject, jlong h) { return jint(view(h).closeSketch()); }
FN(jint, viewLookAtSketch)(JNIEnv*, jobject, jlong h) { return jint(view(h).lookAtSketch()); }
FN(void, viewPicking)(JNIEnv*, jobject, jlong h, jboolean on) { view(h).setPicking(on); }
// Everything to draw: kind, ink, number of points and the points in dp, one after the other. The texts go into `texts`.
FN(jfloatArray, sketchMarks)(JNIEnv* env, jobject, jlong h, jobjectArray texts) {
    std::vector<float> v;
    std::string all;
    for (const auto& m : view(h).sketchMarks()) {
        v.insert(v.end(), {float(m.kind), float(m.ink), float(m.points.size() + (m.kind == Mark::Band))});
        if (m.kind == Mark::Band) v.insert(v.end(), {float(m.width), 0.f}); // comes first, as if it were a point
        for (Dot p : m.points) { v.push_back(float(p.x)); v.push_back(float(p.y)); }
        if (m.kind == Mark::Text || m.kind == Mark::Spot) all += m.text + "\n";
    }
    put(env, texts, all);
    jfloatArray a = env->NewFloatArray(jsize(v.size()));
    env->SetFloatArrayRegion(a, 0, jsize(v.size()), v.data());
    return a;
}
// tool, rule, selected items, freedoms, areas, undo, redo, construction, version, curves and points,
// placed points, news, a number that is different for every selection, selected areas, and the selected text
FN(jintArray, sketchState)(JNIEnv* env, jobject, jlong h) {
    const SketchEditor* e = view(h).editor();
    if (!e) return ints(env, std::vector<jint>(18));
    std::uint32_t key = 0;
    for (int id : e->selection()) key = key * 31 + std::uint32_t(id);
    key = key * 31 + std::uint32_t(e->axis() * 2 + e->picksAxis());
    const auto areas = e->pickedAreas();
    for (const auto& r : areas) key = key * 31 + std::uint32_t(std::hash<std::string>()(r.key));
    return ints(env, std::vector<jint>{jint(e->tool()), jint(e->rule()), jint(e->selection().size()), e->freedoms(), e->areas(), e->canUndo(), e->canRedo(),
                                       e->construction(), e->version(), jint(e->sketch().curves.size() + e->sketch().points.size()) - 1, e->placed(), e->hasNews(), jint(key), jint(areas.size()), e->pickedText() ? e->pickedText()->id : 0, e->axis(), e->picksAxis(), e->centred()});
}
FN(jintArray, sketchPossible)(JNIEnv* env, jobject, jlong h) {
    std::vector<jint> v;
    if (const auto* e = view(h).editor()) for (Rule r : e->possible()) v.push_back(jint(r));
    return ints(env, v);
}
// The selected areas, for Document::areaIds()
FN(jstring, sketchAreas)(JNIEnv* env, jobject, jlong h) {
    std::string all;
    char at[80];
    if (const auto* e = view(h).editor()) for (const auto& r : e->pickedAreas()) { std::snprintf(at, sizeof at, " %.12g %.12g\n", r.inside.x, r.inside.y); all += r.key + at; }
    return text(env, all);
}
FN(jint, centreOf)(JNIEnv* env, jobject, jlong h, jintArray areas) { return jint(doc(h).centreOf(idList(env, areas))); }
FN(jboolean, darken)(JNIEnv*, jobject, jlong h) {
    bool was = false;
    guarded([&] { was = doc(h).darken(); return std::string(); });
    return was;
}
FN(jintArray, areaIds)(JNIEnv* env, jobject, jlong h, jint step, jstring areas) { return ints(env, doc(h).areaIds(step, str(env, areas))); }
// The items of the view that belong to an entry of the browser
FN(jintArray, idsOf)(JNIEnv* env, jobject, jlong h, jstring entry) { return ints(env, doc(h).idsOf(str(env, entry))); }
FN(jstring, sketchHint)(JNIEnv* env, jobject, jlong h) { const auto* e = view(h).editor(); return text(env, e ? e->hint() : ""); }
FN(jstring, sketchMessage)(JNIEnv* env, jobject, jlong h) { auto* e = view(h).editor(); return message(env, e ? e->takeMessage() : ""); }
FN(jstring, sketchText)(JNIEnv* env, jobject, jlong h) { const auto* e = view(h).editor(); return text(env, e ? e->sketch().text() : ""); }
FN(void, sketchReplace)(JNIEnv* env, jobject, jlong h, jstring drawing) {
    Sketch s;
    if (auto* e = view(h).editor(); e && Sketch::read(str(env, drawing), s)) e->replace(std::move(s));
}
// The dimension whose size should be asked for, or 0; out[0] gets its expression.
FN(jint, sketchDimension)(JNIEnv* env, jobject, jlong h, jobjectArray out) {
    auto* e = view(h).editor();
    const int id = e ? e->takeDimension() : 0;
    if (!id || (id > 0 && !e->sketch().rule(id))) return 0;
    put(env, out, e->sizeOf(id));
    return id;
}
FN(jstring, sketchSetDimension)(JNIEnv* env, jobject, jlong h, jint id, jstring expression) {
    auto* e = view(h).editor();
    return message(env, e ? e->setDimension(id, str(env, expression)) : "No sketch is open.");
}
// ---- pictures, any thread -----------------------------------------------------------

// The outlines in a picture. options: shape, level, smooth, speck, left, top, right, bottom; strokes: erase, radius, count, x, y, ...
// Returns how many points, x, y, ... for every outline; svg[0] gets the shapes, about: level, curves, outlines, 1 = too many
FN(jfloatArray, trace)(JNIEnv* env, jobject, jobject bitmap, jdoubleArray options, jfloatArray strokes, jobjectArray svg, jdoubleArray about) {
    std::vector<jfloat> v;
    Traced t;
    if (const std::string error = guarded([&]() -> std::string {
        int w = 0, h = 0;
        std::vector<std::uint8_t> rgba;
        double o[8] = {};
        env->GetDoubleArrayRegion(options, 0, 8, o);
        if (!pixelsOf(env, bitmap, w, h, rgba)) return "This picture cannot be used.";
        TraceOptions want{TraceOptions::Shape(int(o[0])), o[1], o[2], o[3], o[4], o[5], o[6], o[7], {}};
        std::vector<jfloat> s(size_t(env->GetArrayLength(strokes)));
        env->GetFloatArrayRegion(strokes, 0, jsize(s.size()), s.data());
        for (size_t i = 0; i + 3 <= s.size();) {
            TraceOptions::Stroke k{s[i] != 0, s[i + 1], {}};
            const size_t n = size_t(std::max(s[i + 2], 0.f));
            i += 3;
            if (n > (s.size() - i) / 2) break;
            for (size_t j = 0; j < n; ++j, i += 2) k.at.push_back({s[i], s[i + 1]});
            want.strokes.push_back(std::move(k));
        }
        t = trace(rgba.data(), w, h, want);
        for (const auto& path : t.outlines) {
            const auto dots = sampled(path, 0.15);
            v.push_back(float(dots.size()));
            for (const Dot& p : dots) v.insert(v.end(), {float(p.x), float(p.y)});
        }
        return {};
    }); !error.empty()) return nullptr;
    put(env, svg, t.svg());
    const double told[4] = {t.level, double(t.curves), double(t.outlines.size()), t.full ? 1. : 0.};
    env->SetDoubleArrayRegion(about, 0, 4, told);
    jfloatArray out = env->NewFloatArray(jsize(v.size()));
    if (out) env->SetFloatArrayRegion(out, 0, jsize(v.size()), v.data());
    return out;
}
FN(jboolean, transparent)(JNIEnv* env, jobject, jobject bitmap) {
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    return pixelsOf(env, bitmap, w, h, rgba) && transparent(rgba.data(), w, h);
}

// ---- the open sketch, UI thread -----------------------------------------------------

// Sizes of the next shapes, empty ones are left to the pen
FN(jstring, sketchSizes)(JNIEnv* env, jobject, jlong h, jstring first, jstring second) { auto* e = view(h).editor(); return message(env, e ? e->setSizes(str(env, first), str(env, second)) : ""); }
// The selected text: font, style, centred, height, angle and the letters, one in a line
FN(jstring, sketchWords)(JNIEnv* env, jobject, jlong h) {
    const auto* e = view(h).editor();
    const auto* t = e ? e->pickedText() : nullptr;
    return t ? text(env, t->font + "\n" + std::to_string(t->style) + "\n" + (t->centred ? "1" : "0") + "\n" + t->height + "\n" + t->angle + "\n" + t->text) : nullptr;
}
// Changes the selected text, or the next one. `outline`: how many points, x, y, ... for every closed line
FN(jstring, sketchSetWords)(JNIEnv* env, jobject, jlong h, jstring words, jstring font, jint style, jboolean centred, jstring height, jstring angle, jfloatArray outline) {
    auto* e = view(h).editor();
    if (!e) return nullptr;
    std::vector<jfloat> v(size_t(env->GetArrayLength(outline)));
    env->GetFloatArrayRegion(outline, 0, jsize(v.size()), v.data());
    std::vector<std::vector<Dot>> rows;
    for (size_t i = 0; i < v.size();) {
        const size_t n = size_t(std::max(v[i++], 0.f));
        if (n > (v.size() - i) / 2) break;
        std::vector<Dot> row;
        for (size_t k = 0; k < n; ++k) row.push_back({v[i + 2 * k], v[i + 2 * k + 1]});
        rows.push_back(std::move(row));
        i += 2 * n;
    }
    SketchText t;
    t.text = str(env, words);
    t.font = str(env, font);
    t.style = style;
    t.centred = centred;
    t.height = str(env, height);
    t.angle = str(env, angle);
    t.outline = textOutline(rows);
    return message(env, e->setText(std::move(t)));
}
FN(void, sketchTool)(JNIEnv*, jobject, jlong h, jint tool, jint rule) { if (auto* e = view(h).editor()) e->setTool(SketchTool(tool), Rule(rule)); }
FN(jstring, sketchConstrain)(JNIEnv* env, jobject, jlong h, jint rule) { auto* e = view(h).editor(); return message(env, e ? e->constrain(Rule(rule)) : ""); }
// what: 0 undo, 1 redo, 2 delete, 3 construction, 4 escape, 5 sides, 6 corner radius, 7 snap to the grid
FN(void, sketchDo)(JNIEnv*, jobject, jlong h, jint what, jdouble value) {
    auto* e = view(h).editor();
    if (!e) return;
    switch (what) {
    case 0: e->undo(); break;
    case 1: e->redo(); break;
    case 2: e->erase(); break;
    case 3: e->toggleConstruction(); break;
    case 4: e->escape(); break;
    case 5: e->setSides(int(value)); break;
    case 6: e->setRadius(value); break;
    case 7: e->setGrid(value != 0); break;
    case 8: e->setWidth(value); break;
    case 9: e->setEraser(value); break;
    case 10: e->setJoin(value != 0); break;
    case 11: e->setWay(int(value)); break;
    case 12: e->sizesDone(); break;
    case 13: view(h).showBodies(value != 0); break;
    case 14: e->setCopies(int(value)); break;
    case 15: e->pickAxis(value != 0); break;
    case 16: e->mirror(); break;
    default: break;
    }
}

// ---- the 3D view, OpenGL thread ----------------------------------------------------

FN(void, glCreated)(JNIEnv*, jobject, jlong h) { view(h).contextCreated(); }
FN(void, glResize)(JNIEnv*, jobject, jlong h, jint w, jint height, jfloat density) { view(h).resize(w, height, density); }
// 0: done; 1: draw again at once; 2: draw again when nothing moved for a while
FN(jint, glDraw)(JNIEnv*, jobject, jlong h) { return jint(view(h).draw()); }
// Fills a bitmap. 0: not possible, 1: call it again at once, 2: done, 3: in the background nothing can be drawn
FN(jint, glPicture)(JNIEnv* env, jobject, jlong h, jobject bitmap) { // straight into the bitmap: a second copy would take 12 MB and more
    if (eglGetCurrentContext() == EGL_NO_CONTEXT) return 3;
    AndroidBitmapInfo about{};
    void* out = nullptr;
    if (AndroidBitmap_getInfo(env, bitmap, &about) != ANDROID_BITMAP_RESULT_SUCCESS || about.format != ANDROID_BITMAP_FORMAT_RGBA_8888 || about.stride != about.width * 4) return 0;
    if (AndroidBitmap_lockPixels(env, bitmap, &out) != ANDROID_BITMAP_RESULT_SUCCESS || !out) return 0;
    const jint state = jint(view(h).picture(int(about.width), int(about.height), static_cast<unsigned char*>(out)));
    AndroidBitmap_unlockPixels(env, bitmap);
    return state;
}
FN(jint, glPick)(JNIEnv*, jobject, jlong h) {
    return eglGetCurrentContext() == EGL_NO_CONTEXT ? 0 : jint(view(h).pick()); // in the background there is none
}
