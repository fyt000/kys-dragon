package com.kysgame.dragon;

import android.app.AlertDialog;
import android.content.Context;
import android.content.SharedPreferences;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.widget.TextView;
import org.libsdl.app.SDLActivity;

/** Only the visible buttons claim touches. Other pointers go to SDL's surface. */
final class TouchControls extends FrameLayout {
    private static final int INK = 0x99181512, GOLD = 0xbbd9b37a, IVORY = 0xfff5ead2;
    private final Control pad, confirm, back;
    private final TextView toggle;
    private final SharedPreferences prefs;
    private boolean enabled, floating;
    private int size, inset, lift, opacity;
    private String mode = "title";
    // Center Up halfway between straight up and the projected (+18, -9) step.
    private static final double TILT = Math.atan2(18, 9) / 2;
    private static final int[] DIRECTIONS = {KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_RIGHT,
            KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT};
    private static final int HIT_MARGIN = 5;
    private double angle;

    TouchControls(Context context) {
        super(context);
        setMotionEventSplittingEnabled(true);
        pad = new Control(0, "方向键");
        confirm = new Control(KeyEvent.KEYCODE_ENTER, "确认或交互");
        back = new Control(KeyEvent.KEYCODE_ESCAPE, "返回或菜单");
        prefs = context.getSharedPreferences("touch", Context.MODE_PRIVATE);
        enabled = prefs.getBoolean("enabled", true);
        addView(pad);
        addView(confirm);
        addView(back);

        toggle = new TextView(context);
        toggle.setContentDescription("显示或隐藏按键，长按设置");
        toggle.setText("✚");
        toggle.setTextColor(IVORY);
        toggle.setTextSize(20);
        toggle.setGravity(Gravity.CENTER);
        GradientDrawable circle = new GradientDrawable();
        circle.setShape(GradientDrawable.OVAL);
        circle.setColor(INK);
        circle.setStroke(dp(1), GOLD);
        toggle.setBackground(circle);
        toggle.setOnClickListener(v -> {
            enabled = !enabled;
            prefs.edit().putBoolean("enabled", enabled).apply();
            refresh();
        });
        toggle.setOnLongClickListener(v -> {
            settings();
            return true;
        });
        addView(toggle);
        load();
    }

    private void load() {
        size = prefs.getInt("size", 110);
        inset = prefs.getInt("inset", 0);
        lift = prefs.getInt("lift", 0);
        opacity = prefs.getInt("opacity", 85);
        floating = prefs.getBoolean("floating", false);
        refresh();
    }

    void setMode(String next) {
        mode = next;
        angle = mode.equals("world") || mode.equals("scene") || mode.equals("target") ? TILT : 0;
        pad.invalidate();
        refresh();
    }

    private void refresh() {
        releaseKeys();
        boolean hidden = mode.equals("text") || mode.equals("cutscene") || mode.equals("dialogue");
        setVisibility(hidden ? GONE : VISIBLE);
        boolean stick = enabled && floating && (mode.equals("scene") || mode.equals("world"));
        // The SDL thread checks the active mode itself. Publish just the preference.
        DragonActivity.setFloatingStick(enabled && floating);
        pad.setVisibility(enabled && !stick ? VISIBLE : GONE);
        confirm.setVisibility(enabled ? VISIBLE : GONE);
        back.setVisibility(enabled ? VISIBLE : GONE);
        requestLayout();
        pad.reveal();
        confirm.reveal();
        back.reveal();
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        requestApplyInsets();
    }

    @Override public WindowInsets onApplyWindowInsets(WindowInsets window) {
        if (Build.VERSION.SDK_INT >= 30) {
            var safe = window.getInsets(WindowInsets.Type.systemBars() |
                    WindowInsets.Type.displayCutout() | WindowInsets.Type.mandatorySystemGestures());
            setPadding(safe.left, safe.top, safe.right, safe.bottom);
        } else {
            int left = window.getSystemWindowInsetLeft(), right = window.getSystemWindowInsetRight();
            int top = window.getSystemWindowInsetTop(), bottom = window.getSystemWindowInsetBottom();
            if (Build.VERSION.SDK_INT >= 28 && window.getDisplayCutout() != null) {
                var cutout = window.getDisplayCutout();
                left = Math.max(left, cutout.getSafeInsetLeft());
                top = Math.max(top, cutout.getSafeInsetTop());
                right = Math.max(right, cutout.getSafeInsetRight());
                bottom = Math.max(bottom, cutout.getSafeInsetBottom());
            }
            setPadding(left, top, right, bottom);
        }
        return window;
    }

    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        // Measure the usable window, including when Android resizes without recreating the activity.
        float density = getResources().getDisplayMetrics().density;
        int width = (int)((MeasureSpec.getSize(widthSpec) - getPaddingLeft() - getPaddingRight()) / density);
        int height = (int)((MeasureSpec.getSize(heightSpec) - getPaddingTop() - getPaddingBottom()) / density);
        int span = Math.max(0, Math.min(Math.min(144, Math.max(114, width / 6)) * size / 100,
                Math.min(width / 2 - 16, height - 24)));
        int dx = Math.min(inset, Math.max(0, width / 2 - Math.max(span + 10, 60 + span * 59 / 100)));
        int dy = Math.min(lift, Math.max(0, height - Math.max(span + 12, 58 + span * 43 / 100)));
        place(pad, Gravity.LEFT, 10 + dx, 12 + dy, span);
        place(confirm, Gravity.RIGHT, 18 + dx - HIT_MARGIN, 58 + dy - HIT_MARGIN, span * 43 / 100 + 2 * HIT_MARGIN);
        place(back, Gravity.RIGHT, 60 + dx + span / 5 - HIT_MARGIN, 16 + dy - HIT_MARGIN, span * 39 / 100 + 2 * HIT_MARGIN);
        place(toggle, Gravity.RIGHT, 12, 10, 40);
        super.onMeasure(widthSpec, heightSpec);
    }

    @Override protected void onSizeChanged(int w, int h, int oldWidth, int oldHeight) {
        super.onSizeChanged(w, h, oldWidth, oldHeight);
        releaseKeys();
    }

    private SeekBar slider(LinearLayout box, String title, int min, int max, int initial) {
        TextView label = new TextView(box.getContext());
        label.setText(title);
        box.addView(label);
        SeekBar bar = new SeekBar(box.getContext());
        bar.setMax(max - min);
        bar.setProgress(initial - min);
        box.addView(bar);
        return bar;
    }

    private void settings() {
        releaseKeys();
        AlertDialog.Builder dialog = new AlertDialog.Builder(getContext());
        ScrollView scroll = new ScrollView(dialog.getContext());
        LinearLayout box = new LinearLayout(dialog.getContext());
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(24), dp(8), dp(24), dp(8));
        scroll.addView(box);
        CheckBox stick = new CheckBox(dialog.getContext());
        stick.setText("探索时在左半屏拖动摇杆");
        stick.setChecked(floating);
        box.addView(stick);
        SeekBar scale = slider(box, "按键大小", 80, 135, size);
        SeekBar x = slider(box, "向内移动", 0, 96, inset);
        SeekBar y = slider(box, "向上移动", 0, 120, lift);
        SeekBar alpha = slider(box, "不透明度", 30, 100, opacity);
        dialog.setTitle("触控设置").setView(scroll)
            .setNegativeButton("取消", null)
            .setNeutralButton("恢复默认", (d, which) -> {
                prefs.edit().clear().apply();
                enabled = true;
                load();
            })
            .setPositiveButton("保存", (d, which) -> {
                prefs.edit().putInt("size", scale.getProgress() + 80)
                    .putInt("inset", x.getProgress()).putInt("lift", y.getProgress())
                    .putInt("opacity", alpha.getProgress() + 30)
                    .putBoolean("floating", stick.isChecked()).apply();
                load();
            }).show();
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private void place(View view, int side, int margin, int bottom, int size) {
        LayoutParams params = (LayoutParams)view.getLayoutParams();
        params.width = params.height = dp(size);
        params.gravity = side | Gravity.BOTTOM;
        params.setMargins(side == Gravity.LEFT ? dp(margin) : 0, 0,
                side == Gravity.RIGHT ? dp(margin) : 0, dp(bottom));
    }

    void releaseKeys() {
        pad.release();
        confirm.release();
        back.release();
    }

    private final class Control extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path chevron = new Path();
        private final int button;
        private int pointer = -1;
        private int held;
        private final Runnable fade = () -> animate().alpha(opacity * 0.0035f).setDuration(300).start();

        Control(int key, String description) {
            super(TouchControls.this.getContext());
            button = key;
            setContentDescription(description);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setFakeBoldText(true);
        }

        // Lower dialogue panels share the thumb areas. Fade each control
        // independently so using A leaves the text behind the pad readable.
        @Override protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            reveal();
        }

        void reveal() {
            removeCallbacks(fade);
            animate().cancel();
            setAlpha(opacity / 100f);
            if (pointer < 0) postDelayed(fade, 2500);
        }

        // Use SDL's hardware-key path so SDL_GetKeyboardState also sees holds.
        private void press(int key) {
            if (held == key) return;
            if (button == 0 && held != 0) SDLActivity.onNativeKeyUp(held);
            held = key;
            if (button == 0 && held != 0) SDLActivity.onNativeKeyDown(held);
            invalidate();
        }

        void release() {
            if (pointer < 0) return;
            pointer = -1;
            press(0);
            postDelayed(fade, 1200);
        }

        private int direction(float px, float py) {
            float r = getWidth() / 2f;
            float dx = px / r - 1, dy = py / r - 1;
            double distance = Math.hypot(dx, dy);
            if (distance < .12 || distance > 1.4) return 0;
            double x = dx * Math.cos(angle) + dy * Math.sin(angle);
            double y = dy * Math.cos(angle) - dx * Math.sin(angle);
            // Keep the current direction through small slips across a sector edge.
            double along = switch (held) {
                case KeyEvent.KEYCODE_DPAD_LEFT -> -x;
                case KeyEvent.KEYCODE_DPAD_RIGHT -> x;
                case KeyEvent.KEYCODE_DPAD_UP -> -y;
                case KeyEvent.KEYCODE_DPAD_DOWN -> y;
                default -> -1;
            };
            if (along + .1 >= Math.max(Math.abs(x), Math.abs(y))) return held;
            if (Math.abs(x) > Math.abs(y)) return x < 0 ? KeyEvent.KEYCODE_DPAD_LEFT : KeyEvent.KEYCODE_DPAD_RIGHT;
            return y < 0 ? KeyEvent.KEYCODE_DPAD_UP : KeyEvent.KEYCODE_DPAD_DOWN;
        }

        @Override public boolean onTouchEvent(MotionEvent event) {
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    float radius = getWidth() / 2f;
                    if (Math.hypot(event.getX() - radius, event.getY() - radius) > radius) return false;
                    pointer = event.getPointerId(0);
                    reveal();
                    press(button != 0 ? button : direction(event.getX(), event.getY()));
                    break;
                case MotionEvent.ACTION_MOVE:
                    int i = event.findPointerIndex(pointer);
                    if (button == 0 && i >= 0) press(direction(event.getX(i), event.getY(i)));
                    break;
                case MotionEvent.ACTION_POINTER_UP:
                case MotionEvent.ACTION_UP:
                    if (event.getPointerId(event.getActionIndex()) != pointer) break;
                    release();
                    // Menus act on key-up. Only a completed tap may send A/B.
                    if (button != 0 && (event.getFlags() & MotionEvent.FLAG_CANCELED) == 0) {
                        SDLActivity.onNativeKeyDown(button);
                        SDLActivity.onNativeKeyUp(button);
                    }
                    break;
                case MotionEvent.ACTION_CANCEL:
                    release();
                    break;
            }
            return true;
        }

        @Override protected void onDraw(Canvas canvas) {
            float r = getWidth() / 2f;
            if (button != 0) {
                drawKey(canvas, r, r, r - dp(HIT_MARGIN + 1), button, button == KeyEvent.KEYCODE_ENTER ? "A" : "B");
            } else {
                canvas.save();
                canvas.translate(r, r);
                canvas.rotate((float)Math.toDegrees(angle));
                canvas.scale(r / 100, r / 100);
                chevron.rewind();
                chevron.moveTo(0, -80);
                chevron.lineTo(18, -60);
                chevron.lineTo(12, -54);
                chevron.lineTo(0, -67);
                chevron.lineTo(-12, -54);
                chevron.lineTo(-18, -60);
                chevron.close();
                paint.setStrokeWidth(1.5f);
                for (int key : DIRECTIONS) {
                    paint.setStyle(Paint.Style.FILL);
                    paint.setColor(held == key ? 0xffedc78d : INK);
                    canvas.drawArc(-99, -99, 99, 99, -135, 90, true, paint);
                    paint.setColor(held == key ? 0xff201910 : IVORY);
                    canvas.drawPath(chevron, paint);
                    paint.setStyle(Paint.Style.STROKE);
                    paint.setColor(GOLD);
                    canvas.drawArc(-99, -99, 99, 99, -135, 90, true, paint);
                    canvas.rotate(90);
                }
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(0xff201910);
                canvas.drawCircle(0, 0, 12, paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setColor(GOLD);
                canvas.drawCircle(0, 0, 12, paint);
                canvas.restore();
            }
        }

        private void drawKey(Canvas canvas, float x, float y, float radius, int key, String text) {
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(held == key ? GOLD : INK);
            canvas.drawCircle(x, y, radius, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(dp(1));
            paint.setColor(GOLD);
            canvas.drawCircle(x, y, radius, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(held == key ? 0xff201910 : IVORY);
            paint.setTextSize(radius * 0.85f);
            canvas.drawText(text, x, y - (paint.ascent() + paint.descent()) / 2, paint);
        }
    }
}
