package org.gcsa.pbsync.android;

// 首屏只负责未解锁入口的排版，密码、文件授权及网络会话由 Activity 持有。
import android.content.Context;
import android.widget.EditText;
import android.text.TextUtils;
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
    private final LinearLayout footer;
    private Button legacy;
    private LibraryUi.PasswordEye eye;
    final LinearLayout body;
    private final LibraryUi ui;
    private final LinearLayout progress;
    private final TextView operation;

    VaultLandingView(Context context, LibraryUi ui) {
        super(context);
        this.ui=ui;
        setFillViewport(true);
        setBackgroundColor(CANVAS);
        LinearLayout center=ui.column();
        center.setGravity(Gravity.CENTER);
        center.setPadding(ui.dp(16),ui.dp(20),ui.dp(16),ui.dp(20));
        addView(center);
        // 平板限制卡片宽度；窄屏、键盘和放大字号时仍可滚动到底部入口。
        LinearLayout column=new LinearLayout(context) {
            @Override protected void onMeasure(int w,int h) {
                super.onMeasure(MeasureSpec.makeMeasureSpec(Math.min(MeasureSpec.getSize(w),ui.dp(464)),MeasureSpec.EXACTLY),h);
            }
        };
        column.setOrientation(LinearLayout.VERTICAL);
        center.addView(column,new LinearLayout.LayoutParams(-1,-2));
        LinearLayout panel=ui.column();
        panel.setPadding(ui.dp(20),ui.dp(28),ui.dp(20),ui.dp(20));
        panel.setBackground(ui.shape(SURFACE,16,BORDER));
        panel.setElevation(ui.dp(2));
        column.addView(panel,new LinearLayout.LayoutParams(-1,-2));
        LinearLayout header=ui.column();
        header.setGravity(Gravity.CENTER_HORIZONTAL);
        header.addView(ui.brandMark(),new LinearLayout.LayoutParams(ui.dp(48),ui.dp(48)));
        TextView title=ui.text(context.getString(R.string.app_name),20,INK,true);
        title.setGravity(Gravity.CENTER);
        title.setPadding(0,ui.dp(8),0,0);
        title.setAccessibilityHeading(true);
        header.addView(title); panel.addView(header);
        body=ui.column();
        footer=ui.row(); footer.setGravity(Gravity.CENTER);
        column.addView(footer,new LinearLayout.LayoutParams(-1,-2));
        FrameLayout content = new FrameLayout(context);
        LinearLayout.LayoutParams contentSize=new LinearLayout.LayoutParams(-1,-2);
        contentSize.topMargin=ui.dp(18); panel.addView(content,contentSize);
        content.addView(body, new FrameLayout.LayoutParams(-1, -2));

        progress=ui.row();
        progress.setGravity(Gravity.CENTER);
        ProgressBar spinner=new ProgressBar(context);
        spinner.setIndeterminateTintList(ColorStateList.valueOf(ACCENT));
        spinner.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        progress.addView(spinner,new LinearLayout.LayoutParams(ui.dp(20),ui.dp(20)));
        operation=ui.text("",14,INK,true);
        operation.setPadding(ui.dp(10),0,0,0);
        operation.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        progress.addView(operation);
        progress.setVisibility(GONE);
        content.addView(progress, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));
    }

    // INVISIBLE 保留原表单高度并移出读屏和触摸导航；任务结束后只恢复同一页面的输入。
    void setActivity(String label) {
        boolean waiting = label != null;
        if (waiting && eye!=null) eye.mask();
        body.setVisibility(waiting ? INVISIBLE : VISIBLE);
        footer.setVisibility(waiting ? INVISIBLE : VISIBLE);
        if (legacy != null) legacy.setVisibility(waiting ? INVISIBLE : VISIBLE);
        progress.setVisibility(waiting ? VISIBLE : GONE);
        operation.setText(waiting ? label : "");
    }

    void secondary(Button button) {
        legacy = button;
        LinearLayout column = (LinearLayout) footer.getParent();
        button.setBackground(ui.ripple(CANVAS, 8, 0));
        column.addView(button, new LinearLayout.LayoutParams(-1, -2));
    }

    void primary(Button button) {
        body.addView(button,new LinearLayout.LayoutParams(-1,-2));
    }

    void location(String path,Button browse) {
        body.addView(ui.text("数据库路径",13,MUTED,false));
        LinearLayout row=ui.row();
        // 原生 Button 与 TextView 的字体基线不同，使用整行的垂直中心对齐图标和路径。
        row.setBaselineAligned(false);
        TextView value=ui.text(path,14,INK,false);
        value.setSingleLine(true); value.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        row.addView(value,new LinearLayout.LayoutParams(0,-2,1));
        ui.iconAction(browse,Icon.FOLDER,"打开保险库");
        row.addView(browse,new LinearLayout.LayoutParams(ui.dp(48),ui.dp(48)));
        body.addView(row); body.addView(ui.divider());
    }

    void credentials(EditText field,Button unlock) {
        LinearLayout box=ui.row();
        box.setBackground(ui.shape(SURFACE,12,0xff91aaa1));
        box.addView(ui.icon(Icon.LOCK,17,ACCENT),new LinearLayout.LayoutParams(ui.dp(30),ui.dp(48)));
        field.setBackgroundColor(android.graphics.Color.TRANSPARENT);
        field.setPadding(0,0,0,0);
        box.addView(field,new LinearLayout.LayoutParams(0,-2,1));
        eye=ui.new PasswordEye(field,"解锁凭据");
        box.setPadding(ui.dp(2),ui.dp(1),ui.dp(2),ui.dp(1));
        box.addView(eye,new LinearLayout.LayoutParams(ui.dp(44),ui.dp(46)));
        // 只挂载一份编辑框；根据实际提示字宽换行，旋转时输入和选区都留在原控件。
        LinearLayout row=new LinearLayout(getContext()) {
            @Override protected void onMeasure(int w,int h) {
                unlock.measure(MeasureSpec.UNSPECIFIED,MeasureSpec.UNSPECIFIED);
                float min=field.getPaint().measureText(field.getHint().toString())+ui.dp(92)+unlock.getMeasuredWidth();
                boolean stack=MeasureSpec.getSize(w)<min;
                if (box.getLayoutParams().width==LayoutParams.WRAP_CONTENT || stack!=(getOrientation()==VERTICAL)) {
                    setOrientation(stack?VERTICAL:HORIZONTAL);
                    box.setLayoutParams(new LayoutParams(stack?-1:0,-2,stack?0:1));
                    LayoutParams action=new LayoutParams(stack?-1:-2,-2);
                    if (stack) action.topMargin=ui.dp(8); else action.setMarginStart(ui.dp(8));
                    unlock.setLayoutParams(action);
                }
                super.onMeasure(w,h);
            }
        };
        unlock.setMinimumWidth(ui.dp(72)); unlock.setMinWidth(ui.dp(72));
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.addView(box,new LinearLayout.LayoutParams(-2,-2)); row.addView(unlock);
        LinearLayout.LayoutParams size=new LinearLayout.LayoutParams(-1,-2);
        size.topMargin=ui.dp(14); body.addView(row,size);
    }

    // 卡外两项共享可用宽度，放大字号可在按钮内换行。
    void alternatives(Button create,Button remote) {
        LinearLayout.LayoutParams size=new LinearLayout.LayoutParams(0,-2,1);
        for (Button b:new Button[]{create,remote}) {
            b.setBackground(ui.ripple(CANVAS,8,0));
            b.setPadding(ui.dp(4),ui.dp(4),ui.dp(4),ui.dp(4));
        }
        footer.setPadding(ui.dp(12),ui.dp(6),ui.dp(12),0);
        footer.addView(create,size);
        LinearLayout.LayoutParams remoteSize=new LinearLayout.LayoutParams(0,-2,1);
        remoteSize.setMarginStart(ui.dp(12));
        footer.addView(remote,remoteSize);
    }
}
