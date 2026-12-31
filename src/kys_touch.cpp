#include "kys_touch.h"
#include <algorithm>
#include <cmath>
#if defined(__ANDROID__)
#include <atomic>
#include <jni.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace kysppc
{
#if defined(__ANDROID__)
static std::atomic_bool floating;

extern "C" JNIEXPORT void JNICALL Java_com_kysgame_dragon_DragonActivity_setFloatingStick(
    JNIEnv*, jclass, jboolean enabled)
{ floating = enabled; }
#endif

bool floatingStickEnabled()
{
#if defined(__ANDROID__)
    return floating;
#elif defined(__EMSCRIPTEN__)
    return EM_ASM_INT({ return Module.touchControls && Module.touchControls.floating ? 1 : 0; });
#else
    return false;
#endif
}

void TouchInput::frame()
{
    if (published == mode) return;
    published = mode;
    if (active && startedIn != mode) cancel();
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    constexpr const char* names[]{ "title", "world", "scene", "menu", "battle", "target", "dialogue", "cutscene",
        "text" };
    const char* name = names[static_cast<int>(mode)];
#if defined(__ANDROID__)
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!activity) return;
    auto type = env->GetObjectClass(activity);
    auto method = env->GetMethodID(type, "setTouchMode", "(Ljava/lang/String;)V");
    auto value = env->NewStringUTF(name);
    env->CallVoidMethod(activity, method, value);
    env->DeleteLocalRef(value);
    env->DeleteLocalRef(type);
    env->DeleteLocalRef(activity);
#else
    EM_ASM(
        {
            if (Module.touchControls) Module.touchControls.setMode(UTF8ToString($0));
        },
        name);
#endif
#endif
}

void TouchInput::cancel()
{
    active = multi = consumed = dragged = stick = false;
    direction = 0;
}

SDL_Event TouchInput::finger(const SDL_TouchFingerEvent& e, int width, int height, bool floating)
{
    // Measure distances in logical game units, independent of device density.
    const SDL_FPoint point{ e.x * 800, e.y * 450 };
    SDL_Event result{ };
    auto steer = [&](SDL_Keycode next)
    {
        if (direction != next)
        {
            result.type = next ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            result.key.key = next ? next : direction;
            result.key.down = next != 0;
            direction = next;
        }
    };
    auto wheel = [&](int ticks)
    {
        result.type = SDL_EVENT_MOUSE_WHEEL;
        result.wheel.which = SDL_TOUCH_MOUSEID;
        result.wheel.integer_y = ticks;
        result.wheel.mouse_x = anchor.x * width / 800;
        result.wheel.mouse_y = anchor.y * height / 450;
    };
    auto distance = [&]
    {
        return std::hypot(first.point.x - second.point.x, first.point.y - second.point.y);
    };
    if (e.type == SDL_EVENT_FINGER_DOWN)
    {
        if (!active)
        {
            active = true;
            startedIn = mode;
            start = e.timestamp;
            anchor = knob = point;
            first = { e.fingerID, point };
            scrollY = point.y;
            stick = floating && (mode == TouchMode::World || mode == TouchMode::Scene) && point.x < 400;
        }
        else if (!multi && e.fingerID != first.id)
        {
            multi = consumed = true;
            steer(0);
            second = { e.fingerID, point };
            span = distance();
        }
        return result;
    }
    if (!active || (e.fingerID != first.id && (!multi || e.fingerID != second.id))) return result;
    if (mode != startedIn || e.type == SDL_EVENT_FINGER_CANCELED)
    {
        steer(0);
        cancel();
        return result;
    }
    if (multi)
    {
        if (e.type == SDL_EVENT_FINGER_UP)
            cancel();
        else if (mode == TouchMode::World)
        {
            (e.fingerID == first.id ? first : second).point = point;
            const float current = distance();
            if (std::abs(current - span) >= std::max(35.f, span * .22f))
            {
                wheel(current > span ? 1 : -1);
                span = current;
            }
        }
        return result;
    }
    first.point = point;
    const float dx = point.x - anchor.x, dy = point.y - anchor.y;
    const float length = std::hypot(dx, dy);
    dragged |= length >= 14;
    if (e.type == SDL_EVENT_FINGER_UP)
    {
        steer(0);
        if (!consumed && !dragged && point.x >= 0 && point.x < 800 && point.y >= 0 && point.y < 450)
        {
            result.type = SDL_EVENT_MOUSE_BUTTON_UP;
            result.button.which = SDL_TOUCH_MOUSEID;
            result.button.button = SDL_BUTTON_LEFT;
            result.button.timestamp = e.timestamp;
            result.button.x = e.x * width;
            result.button.y = e.y * height;
            if ((mode == TouchMode::Target || mode == TouchMode::Battle) && e.timestamp >= start + SDL_MS_TO_NS(450))
                result.type = SDL_EVENT_MOUSE_BUTTON_DOWN;    // Inspection only. No following tap.
        }
        cancel();
        return result;
    }
    if (!dragged) return result;
    consumed = true;
    if (stick)
    {
        const float factor = 38 / std::max(length, 38.f);
        knob = { anchor.x + dx * factor, anchor.y + dy * factor };
        steer(length < 11                   ? 0 :
                std::abs(dx) > std::abs(dy) ? (dx < 0 ? SDLK_LEFT : SDLK_RIGHT) :
                                              (dy < 0 ? SDLK_UP : SDLK_DOWN));
    }
    else if (mode == TouchMode::Menu || mode == TouchMode::Battle)
    {
        const int rows = int((point.y - scrollY) / 30);
        if (rows && std::abs(dy) > std::abs(dx))
        {
            wheel(rows);
            scrollY += rows * 30;
        }
    }
    return result;
}
}
