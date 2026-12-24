// The bridge between Kotlin (Native.kt) and the C++ core.
#include "render/View.h"
#include <EGL/egl.h>
#include <Standard_Failure.hxx>
#include <algorithm>
#include <cerrno>
#include <jni.h>
#include <string>
#include <unistd.h>
#include <zlib.h>

using namespace tabcad;

#define FN(ret, name) extern "C" JNIEXPORT ret JNICALL Java_io_github_g4uc_tabcad_kt_Native_##name

namespace {
constexpr size_t kMaxFile = size_t(200) << 20;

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
std::vector<std::uint32_t> idList(JNIEnv* env, jintArray a) {
    std::vector<std::uint32_t> v(size_t(env->GetArrayLength(a)));
    env->GetIntArrayRegion(a, 0, jsize(v.size()), reinterpret_cast<jint*>(v.data()));
    return v;
}
jstring message(JNIEnv* env, const std::string& s) { return s.empty() ? nullptr : env->NewStringUTF(s.c_str()); }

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
} // namespace

// ---- parts; all of these run on one thread ------------------------------------

FN(jlong, newFile)(JNIEnv*, jobject) { return create(&Document::empty); }
FN(jlong, newTestPart)(JNIEnv*, jobject) { return create(&Document::testPart); }

// Returns 0 and puts the reason into error[0] when the file cannot be opened.
FN(jlong, open)(JNIEnv* env, jobject, jint fd, jobjectArray error) {
    std::unique_ptr<Document> d;
    const std::string e = guarded([&] {
        std::string data, why;
        if (readAll(fd, data, why)) d = Document::open(data, why);
        return why;
    });
    if (e.empty() && d) return jlong(d.release());
    env->SetObjectArrayElement(error, 0, env->NewStringUTF(e.empty() ? "The file cannot be opened." : e.c_str()));
    return 0;
}
FN(void, free)(JNIEnv*, jobject, jlong h) { delete reinterpret_cast<Document*>(h); }

// kind: 0 = .tabcad, 1 = STL, 2 = whichever keeps the whole part. Returns a checksum, or 0 on failure.
FN(jlong, write)(JNIEnv*, jobject, jlong h, jint fd, jint kind) {
    jlong sum = 0;
    guarded([&] {
        const std::string data = kind == 0 ? doc(h).save() : kind == 1 ? doc(h).exportStl() : doc(h).backup();
        if (!data.empty() && writeAll(fd, data)) sum = checksum(data);
        return std::string();
    });
    return sum;
}
FN(jlong, checksum)(JNIEnv*, jobject, jint fd) {
    std::string data, error;
    return readAll(fd, data, error) ? checksum(data) : 0;
}

FN(jstring, fillet)(JNIEnv* env, jobject, jlong h, jintArray ids, jint revision, jdouble radius, jboolean preview) {
    const auto items = idList(env, ids);
    return message(env, guarded([&] { return doc(h).fillet(items, revision, radius, preview); }));
}
FN(jboolean, filletWorks)(JNIEnv* env, jobject, jlong h, jintArray ids, jint revision, jdouble radius) {
    const auto items = idList(env, ids);
    bool works = false;
    guarded([&] { works = doc(h).filletWorks(items, revision, radius); return std::string(); });
    return works;
}
FN(jstring, box)(JNIEnv* env, jobject, jlong h, jdouble length, jdouble width, jdouble height, jboolean preview) {
    return message(env, guarded([&] { return doc(h).box(length, width, height, preview); }));
}
FN(void, endPreview)(JNIEnv*, jobject, jlong h) { doc(h).endPreview(); }
FN(jstring, goTo)(JNIEnv* env, jobject, jlong h, jint step) {
    return message(env, guarded([&] { return doc(h).goTo(step); }));
}
FN(jstring, setActive)(JNIEnv* env, jobject, jlong h, jboolean active) {
    return message(env, guarded([&] { doc(h).setActive(active); return std::string(); }));
}
FN(jobjectArray, labels)(JNIEnv* env, jobject, jlong h) {
    const auto l = doc(h).labels();
    jobjectArray a = env->NewObjectArray(jsize(l.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < l.size(); ++i) {
        jstring s = env->NewStringUTF(l[i].c_str());
        env->SetObjectArrayElement(a, jsize(i), s);
        env->DeleteLocalRef(s);
    }
    return a;
}
FN(jint, step)(JNIEnv*, jobject, jlong h) { return doc(h).step(); }
FN(jboolean, isMesh)(JNIEnv*, jobject, jlong h) { return doc(h).meshOnly(); }
FN(jboolean, hasBody)(JNIEnv*, jobject, jlong h) { return !doc(h).noBody(); }
FN(jboolean, timelineSaved)(JNIEnv*, jobject, jlong h) { return doc(h).timelineSaved(); }
FN(jboolean, isNative)(JNIEnv*, jobject, jlong h) { return doc(h).native(); }

// The view keeps this for itself, so a part can be closed at any time.
FN(jlong, scene)(JNIEnv*, jobject, jlong h) { return jlong(new std::shared_ptr<Scene>(doc(h).scene())); }

// ---- the 3D view, UI thread ------------------------------------------------------

FN(jlong, viewCreate)(JNIEnv*, jobject) { return jlong(new View); }
FN(jint, viewShow)(JNIEnv*, jobject, jlong h, jlong scene) { // takes over what scene() returned
    std::unique_ptr<std::shared_ptr<Scene>> s(reinterpret_cast<std::shared_ptr<Scene>*>(scene));
    return jint(view(h).show(s ? *s : nullptr));
}
FN(jint, viewContentChanged)(JNIEnv*, jobject, jlong h) { return jint(view(h).contentChanged()); }
FN(jint, viewPreviewChanged)(JNIEnv* env, jobject, jlong h, jintArray failed) { return jint(view(h).previewChanged(idList(env, failed))); }
FN(jint, viewStyle)(JNIEnv*, jobject, jlong h, jboolean dark, jboolean body, jboolean grid, jboolean endless, jboolean contrast) {
    return jint(view(h).setStyle({bool(dark), bool(body), bool(grid), bool(endless), bool(contrast)}));
}
FN(jint, viewFit)(JNIEnv*, jobject, jlong h) { return jint(view(h).fit()); }
FN(jint, viewZoom)(JNIEnv*, jobject, jlong h, jfloat factor) { return jint(view(h).zoomBy(factor)); }
FN(jint, viewOrbit)(JNIEnv*, jobject, jlong h, jfloat dx, jfloat dy) { return jint(view(h).orbitBy({dx, dy})); }
FN(jint, viewAngles)(JNIEnv*, jobject, jlong h, jfloat yaw, jfloat pitch) { return jint(view(h).setAngles(yaw, pitch)); }
FN(jint, viewClearSelection)(JNIEnv*, jobject, jlong h) { return jint(view(h).clearSelection()); }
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
FN(jboolean, viewHolding)(JNIEnv*, jobject, jlong h) { return view(h).holding(); }
FN(jintArray, viewSelection)(JNIEnv* env, jobject, jlong h) {
    const auto ids = view(h).selection();
    jintArray a = env->NewIntArray(jsize(ids.size()));
    env->SetIntArrayRegion(a, 0, jsize(ids.size()), reinterpret_cast<const jint*>(ids.data()));
    return a;
}
FN(jint, viewRevision)(JNIEnv*, jobject, jlong h) { return view(h).selectionRevision(); }
// yaw, pitch, half height, target x y z, menu x y
FN(void, viewState)(JNIEnv* env, jobject, jlong h, jfloatArray out) {
    const Camera c = view(h).camera();
    const Vec2 m = view(h).menuAt();
    const float v[8] = {c.yaw, c.pitch, c.halfHeight, c.target.x, c.target.y, c.target.z, m.x, m.y};
    env->SetFloatArrayRegion(out, 0, 8, v);
}

// ---- the 3D view, OpenGL thread ----------------------------------------------------

FN(void, glCreated)(JNIEnv*, jobject, jlong h) { view(h).contextCreated(); }
FN(void, glResize)(JNIEnv*, jobject, jlong h, jint w, jint height, jfloat density) { view(h).resize(w, height, density); }
FN(void, glDraw)(JNIEnv*, jobject, jlong h) { view(h).draw(); }
FN(jint, glPick)(JNIEnv*, jobject, jlong h) {
    return eglGetCurrentContext() == EGL_NO_CONTEXT ? 0 : jint(view(h).pick()); // in the background there is none
}
