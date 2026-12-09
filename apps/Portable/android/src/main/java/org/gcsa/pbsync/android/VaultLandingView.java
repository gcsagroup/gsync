package org.gcsa.pbsync.android;

// 首屏只负责未解锁入口的排版，密码、文件授权及网络会话由 Activity 持有。
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.View;
import android.content.res.ColorStateList;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ProgressBar;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import static org.gcsa.pbsync.android.LibraryUi.*;

final class VaultLandingView extends ScrollView {
    private static final int[] RING_RADII = {84, 116, 148};
    final LinearLayout body;
    private final LibraryUi ui;
    private final LinearLayout progress;
    private final TextView operation;

    VaultLandingView(Context context, LibraryUi ui, boolean recent) {
        super(context);
        this.ui=ui;
        setFillViewport(true);
        setBackground(new GradientDrawable(GradientDrawable.Orientation.TL_BR,
            new int[]{0xfff5f8ef,0xffedf5ee,0xffd5e9de}));
        LinearLayout center=ui.column();
        center.setGravity(Gravity.CENTER);
        center.setPadding(ui.dp(16),ui.dp(20),ui.dp(16),ui.dp(20));
        addView(center);
        // 限制平板上的阅读宽度。键盘和较大的系统字号均可通过滚动到达所有入口。
        LinearLayout panel=new LinearLayout(context) {
            @Override protected void onMeasure(int w,int h) {
                super.onMeasure(MeasureSpec.makeMeasureSpec(Math.min(MeasureSpec.getSize(w),ui.dp(464)),MeasureSpec.EXACTLY),h);
            }
        };
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(ui.shape(SURFACE,17,0));
        panel.setClipToOutline(true);
        panel.setElevation(ui.dp(3));
        center.addView(panel,new LinearLayout.LayoutParams(-1,-2));
        LinearLayout banner=new LinearLayout(context) {
            final Paint rings=new Paint(Paint.ANTI_ALIAS_FLAG);
            @Override protected void onDraw(Canvas canvas) {
                super.onDraw(canvas);
                rings.setStyle(Paint.Style.STROKE); rings.setStrokeWidth(ui.dp(1)); rings.setColor(0xff306356);
                for (int radius : RING_RADII)
                    canvas.drawCircle(getWidth()-ui.dp(8),getHeight()+ui.dp(38),ui.dp(radius),rings);
            }
        };
        banner.setWillNotDraw(false);
        banner.setOrientation(LinearLayout.VERTICAL);
        banner.setBackgroundColor(0xff14433a);
        banner.setPadding(ui.dp(24),ui.dp(22),ui.dp(24),ui.dp(20));
        LinearLayout brand=ui.row();
        brand.addView(ui.badge(Icon.LOCK,19,SURFACE,ACCENT),new LinearLayout.LayoutParams(ui.dp(32),ui.dp(32)));
        TextView name=ui.text("PBsync",14,0xffe0f1e6,true);
        name.setPadding(ui.dp(10),0,0,0); brand.addView(name);
        banner.addView(brand);
        TextView title=ui.text(recent?"解锁保险库":"我的保险库",LibraryUi.TITLE_SP,SURFACE,true);
        title.setPadding(0,ui.dp(14),0,0); title.setAccessibilityHeading(true);
        banner.addView(title);
        panel.addView(banner);
        body=ui.column(); body.setPadding(ui.dp(20),ui.dp(20),ui.dp(20),ui.dp(20));
        FrameLayout content = new FrameLayout(context);
        panel.addView(content);
        content.addView(body, new FrameLayout.LayoutParams(-1, -2));

        progress = ui.column();
        progress.setGravity(Gravity.CENTER);
        FrameLayout badge = new FrameLayout(context);
        badge.setBackground(ui.shape(0xffe8f4ed, 26, 0));
        ProgressBar spinner = new ProgressBar(context);
        spinner.setIndeterminateTintList(ColorStateList.valueOf(ACCENT));
        spinner.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        badge.addView(spinner, new FrameLayout.LayoutParams(ui.dp(24), ui.dp(24), Gravity.CENTER));
        progress.addView(badge, new LinearLayout.LayoutParams(ui.dp(52), ui.dp(52)));
        operation = ui.text("", 16, INK, true);
        operation.setGravity(Gravity.CENTER);
        operation.setPadding(0, ui.dp(12), 0, 0);
        operation.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        progress.addView(operation);
        progress.setVisibility(GONE);
        content.addView(progress, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));
    }

    // INVISIBLE 保留原表单高度并移出读屏和触摸导航；任务结束后只恢复同一页面的输入。
    void setActivity(String label) {
        boolean waiting = label != null;
        body.setVisibility(waiting ? INVISIBLE : VISIBLE);
        progress.setVisibility(waiting ? VISIBLE : GONE);
        operation.setText(waiting ? label : "");
    }

    void primary(Button button) {
        body.addView(button,new LinearLayout.LayoutParams(-1,-2));
    }

    // 次级入口等宽；字体放大导致标题放不下时整组纵排，保留原生触摸与焦点区域。
    void alternatives(Button... buttons) {
        LinearLayout row=new LinearLayout(getContext()) {
            @Override protected void onMeasure(int w,int h) {
                int widest=0;
                for(Button button:buttons) widest=Math.max(widest,(int)Math.ceil(button.getPaint().measureText(button.getText().toString()))+ui.dp(16));
                boolean stack=MeasureSpec.getSize(w)<buttons.length*widest+(buttons.length-1)*ui.dp(8);
                int orientation=stack?VERTICAL:HORIZONTAL;
                if(getChildCount()!=0 && (getOrientation()!=orientation || getChildAt(0).getLayoutParams().width==LayoutParams.WRAP_CONTENT)) {
                    setOrientation(orientation);
                    for(int i=0;i<buttons.length;i++) {
                        LayoutParams params=new LayoutParams(stack?-1:0,-2,stack?0:1);
                        if(i>0) { if(stack) params.topMargin=ui.dp(6); else params.setMarginStart(ui.dp(8)); }
                        buttons[i].setLayoutParams(params);
                    }
                }
                super.onMeasure(w,h);
            }
        };
        for(Button button:buttons) {
            button.setTextSize(14); button.setPadding(ui.dp(8),ui.dp(6),ui.dp(8),ui.dp(6));
            row.addView(button,new LinearLayout.LayoutParams(-2,-2));
        }
        LinearLayout.LayoutParams params=new LinearLayout.LayoutParams(-1,-2);
        params.topMargin=ui.dp(12); body.addView(row,params);
    }
}
