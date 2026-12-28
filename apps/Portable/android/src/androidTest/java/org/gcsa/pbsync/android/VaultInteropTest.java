package org.gcsa.pbsync.android;

// 只处理宿主测试传入的合成数据，在真实 Android SQLCipher、Keystore 和网络实现上验证互读。
import android.app.Activity;
import android.app.Instrumentation;
import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.AdaptiveIconDrawable;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.InsetDrawable;
import android.os.Bundle;
import android.util.TypedValue;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.atomic.AtomicReference;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.TextView;
import org.gcsa.pbsync.DavStorage;
import org.gcsa.pbsync.RemoteVault;
import org.gcsa.pbsync.SpaceSession;

public final class VaultInteropTest extends Instrumentation {
    private Bundle options;
    @Override public void onCreate(Bundle arguments) { super.onCreate(arguments); options = arguments; start(); }

    static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    /** 按系统实际的 sp 换算核对窄屏与常规字号，兼容非线性字体缩放。 */
    static void checkTextSize(TextView view, int sp) {
        // 不把密码、密钥或输入值拼进失败报告。
        check(view != null, "未找到待校验的文字控件");
        float expected = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, sp, view.getResources().getDisplayMetrics());
        check(Math.abs(view.getTextSize() - expected) < 1, "预期 " + sp + "sp，实际 " + view.getTextSize() + "px");
    }

    // 只在测试的合成页面和窗口中按控件类型与可见标签定位，避免依赖布局坐标。
    static View find(View view, Class<?> type,String label) {
        if(type.isInstance(view) && (label==null || label.equals(view.getContentDescription()) || (view instanceof TextView text && label.contentEquals(text.getText())))) return view;
        if(view instanceof ViewGroup group) for(int i=0;i<group.getChildCount();i++) {
            View result=find(group.getChildAt(i),type,label);
            if(result!=null) return result;
        }
        return null;
    }
    // 首屏不创建底部资料库导航；避免不可见控件仍被读屏或键盘访问。
    private static void verifyLockedHome(View root,boolean recent) {
        for(String tab:new String[]{"收藏夹","密码库","同步","AI 助手"})
            check(find(root,android.widget.LinearLayout.class,tab)==null && find(root,TextView.class,tab)==null,"锁定时仍出现导航："+tab);
        check(find(root,TextView.class,"Gsync")!=null,"首屏缺少产品名");
        check(find(root,TextView.class,"数据库路径")==null,"锁屏不应显示数据库路径");
        check((find(root,TextView.class,"切换")!=null)==recent,"切换入口与当前状态不符");
        check((find(root,Button.class,"打开保险库")==null)==recent,"首次打开与切换入口重复");
        check((find(root, Button.class, "密码生成器") == null) == recent, "独立密码生成器只应在欢迎页显示");
        for(String action:new String[]{"新建保险库","连接服务器"})
            check(find(root,Button.class,action)!=null,"首屏缺少"+action);
        check((find(root,VaultWelcomeActions.class,null)==null)==recent,"欢迎页和解锁页入口混用");
        check(find(root,TextView.class,"保险库文件不存在，请重新选择。")==null
            && find(root,TextView.class,"所选文件不存在，已返回上次打开的保险库。")==null
            && find(root,TextView.class,"无法访问文件，请检查位置和读写权限。")==null,"清理后仍有文件提示");
        check((find(root,EditText.class,null)!=null)==recent,"密码框与最近位置状态不符");
    }
    // 本地与远端只显示可识别名称。系统授权 ID、私有目录和地址参数不应出现在锁屏。
    private static void verifyVaultLabels() {
        check(VaultLocations.label("/data/private/日常.GSYNC").name().equals("日常"), "未简化本地文件名");
        check(VaultLocations.label("content://test/document/primary%3AFiles%2Fhome.gsync").name().equals("home"),
            "文档 URI 未提取文件名");
        check(VaultLocations.label("content://test/tree/data?pbsyncLocalName=work.gsync").name().equals("work"),
            "文档树未使用选中的子文件名");
        check(VaultLocations.label("content://test/document/654321").name().equals("已选文件"), "暴露授权 ID");
        var remote = VaultLocations.label("https://example.test:8443/dav/notes/?id=private");
        check(remote.name().equals("notes") && remote.source().equals("服务器 · example.test:8443"), "远端名称错误");
        var root = VaultLocations.label("https://example.test/WebDAV/");
        check(root.name().equals("example.test") && root.source().equals("服务器"), "服务入口误作库名");
    }

    // 手机和宽屏均保留独占一行的主操作；模拟键盘压缩高度，不能丢失输入和选区。
    private void verifyUnlockWidths(Activity screen) throws Exception {
        verifyVaultLabels();
        LibraryUi ui=new LibraryUi(screen);
        VaultLandingView card=new VaultLandingView(screen,ui,false);
        View title=find(card,TextView.class,"Gsync");
        ViewGroup header=(ViewGroup)title.getParent();
        View mark=header.getChildAt(0);
        // 比较系统实际加载的启动器前景与首屏位图，避免任一入口退回通用锁或盾牌。
        var launcher = screen.getDrawable(screen.getApplicationInfo().icon);
        check(launcher instanceof AdaptiveIconDrawable icon
            && icon.getForeground() instanceof InsetDrawable inset
            && inset.getDrawable() instanceof BitmapDrawable foreground
            && mark instanceof ImageView image && image.getDrawable() instanceof BitmapDrawable landing
            && foreground.getBitmap().sameAs(landing.getBitmap()), "桌面和解锁页图标不一致");
        String path = "/data/private/日常收藏.gsync";
        boolean[] switched = {false};
        card.location(VaultLocations.label(path), () -> switched[0] = true);
        View name = find(card, TextView.class, "日常收藏");
        check(name != null && find(card, TextView.class, path) == null, "未使用精简库名");
        View location = (View)name.getParent().getParent();
        check(location.performClick() && switched[0], "点库名不能切换保险库");
        EditText field = ((MainActivity)screen).input("主密码或恢复密钥", "", true);
        Button submit = ui.button("解锁", true, () -> {});
        card.credentials(field, submit);
        boolean narrow = screen.getResources().getConfiguration().screenWidthDp < 360;
        checkTextSize((TextView)name, narrow ? 14 : 15);
        checkTextSize(field, narrow ? 14 : 15);
        checkTextSize(submit, narrow ? 14 : 15);
        int[] invoked = new int[2];
        card.actions(() -> {}, () -> invoked[0]++, () -> invoked[1]++, () -> { throw new AssertionError("解锁页不应调用生成器"); });
        VaultUnlockActions shortcuts = (VaultUnlockActions)find(card, VaultUnlockActions.class, null);
        check(shortcuts != null && shortcuts.getChildCount() == 2, "解锁页只应显示新建和连接");
        // 失败后恢复原表单和切换入口，无需重建解锁页。
        card.setActivity(VaultLandingView.Operation.UNLOCK);
        check(!location.isEnabled(), "验证期间仍可切库");
        var spinner = (android.widget.ProgressBar)find((View)submit.getParent(), android.widget.ProgressBar.class, null);
        check(spinner != null && spinner.isIndeterminate() && spinner.getVisibility() == View.VISIBLE
            && submit.length() == 0, "解锁按钮应仅显示旋转进度");
        card.setActivity(null);
        check(location.isEnabled() && field.isEnabled() && submit.isEnabled()
            && spinner.getVisibility() == View.GONE && submit.getContentDescription() == null
            && "解锁".contentEquals(submit.getText()), "验证结束后不能原地重试");
        // 空凭据截图的第一个视口与运行窗口的字号档位对应，后续重排继续验证选区。
        int[] small = {320, 640}, large = {448, 920};
        int[][] viewports = {narrow ? small : large, narrow ? large : small, {448, 460}, {200, 380}, {640, 340}, large};
        for (int[] viewport : viewports) {
            int width = ui.dp(viewport[0]), height = ui.dp(viewport[1]);
            card.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
            card.layout(0, 0, width, height);
            check(viewport[1] < 600 ? mark.getRight() <= title.getLeft() : mark.getBottom() <= title.getTop(),
                "品牌区未适配可用高度");
            // 品牌和库名保持在同一组，高屏不能把多余空间插入两者之间。
            android.graphics.Rect brandArea = new android.graphics.Rect(), libraryArea = new android.graphics.Rect();
            title.getDrawingRect(brandArea);
            location.getDrawingRect(libraryArea);
            card.offsetDescendantRectToMyCoords(title, brandArea);
            card.offsetDescendantRectToMyCoords(location, libraryArea);
            int gap = libraryArea.top - brandArea.bottom;
            check(gap >= 0 && gap <= ui.dp(44), "应用名与库名重叠或间距过大");
            View box = (View)field.getParent();
            check(location.getParent() == box.getParent() && box.getTop() - location.getBottom() == ui.dp(1),
                "库名和口令应在同一框内，仅用一条细线分隔");
            check(((View)box.getParent()).getBottom() <= ((View)submit.getParent()).getTop() && box.getWidth() == submit.getWidth()
                && submit.getHeight() >= ui.dp(52), "解锁按钮未独占整行或点击区域过小");
            check(location.getHeight() >= ui.dp(48) && name.getWidth() > 0, "切换入口无法点击");
            verifyShortcuts(card, submit, shortcuts, ui, viewport[0]);
            if (viewport[1] == 920) {
                android.graphics.Rect area = new android.graphics.Rect();
                submit.getDrawingRect(area);
                card.offsetDescendantRectToMyCoords(submit, area);
                check(area.centerY() > height / 2 && area.bottom < height, "解锁按钮不在手机下半屏");
                // 收紧按钮间距后，品牌区仍应保持在高屏的上部。
                mark.getDrawingRect(area);
                card.offsetDescendantRectToMyCoords(mark, area);
                check(area.top <= height / 4, "解锁页顶部留白过大");
            }
            if (field.length() == 0) {
                if (options.containsKey("render")) renderFixture(screen, card, "landing");
                field.setText("layout-fixture");
                field.setSelection(2, 4);
            }
            check(field.getSelectionStart() == 2 && field.getSelectionEnd() == 4
                && "layout-fixture".contentEquals(field.getText()), "重排丢失输入或选区");
        }
        for (int i = 0; i < invoked.length; i++) {
            check(shortcuts.getChildAt(i).performClick() && invoked[i] == 1, "快捷操作与实际行为不符");
        }
    }

    /** 两个次按钮紧跟解锁，等分可用宽度且外沿对齐。极窄窗口换行后也要保留完整按钮。 */
    private static void verifyShortcuts(VaultLandingView card, Button submit, VaultUnlockActions shortcuts,
                                        LibraryUi ui, int width) {
        android.graphics.Rect primary = new android.graphics.Rect(), row = new android.graphics.Rect();
        submit.getDrawingRect(primary);
        shortcuts.getDrawingRect(row);
        card.offsetDescendantRectToMyCoords(submit, primary);
        card.offsetDescendantRectToMyCoords(shortcuts, row);
        int gap = ui.dp(12);
        check(row.top - primary.bottom == gap && row.left == primary.left && row.right == primary.right,
            "次按钮未紧靠解锁或外沿未对齐");
        boolean horizontal = shortcuts.getOrientation() == android.widget.LinearLayout.HORIZONTAL;
        float scale = shortcuts.getResources().getConfiguration().fontScale;
        if (width >= 320 && scale <= 1.3f) check(horizontal, "常规手机宽度下应并排显示");
        if (width == 200 && scale >= 1f) check(!horizontal, "极窄窗口未切换到纵排");
        View first = shortcuts.getChildAt(0), second = shortcuts.getChildAt(1);
        if (horizontal) {
            check(Math.abs(first.getWidth() - second.getWidth()) <= 1
                && first.getWidth() + gap + second.getWidth() == primary.width()
                && first.getTop() == second.getTop(), "次按钮未等分整行或间距不一致");
        } else {
            check(first.getWidth() == primary.width() && second.getWidth() == primary.width()
                && second.getTop() - first.getBottom() == gap, "纵排按钮未占满整行或间距不一致");
        }
        for (int i = 0; i < shortcuts.getChildCount(); i++) {
            Button action = (Button)shortcuts.getChildAt(i);
            check(action.isEnabled() && action.isClickable(), "次按钮无法点击");
            check(action.getTextSize() == submit.getTextSize() && action.getCurrentTextColor() == LibraryUi.ACCENT,
                "次按钮字号或颜色不符");
            // 图标只装饰原生按钮，图文整体居中，标题仍是独立的读屏名称。
            var icon = action.getCompoundDrawablesRelative()[0];
            String title = i == 0 ? "新建保险库" : "连接服务器";
            check(icon != null && icon.getBounds().width() > 0 && title.contentEquals(action.getText()),
                "次按钮缺少前置图标或标题");
            if (action.getLineCount() == 1) {
                float content = icon.getBounds().width() + action.getCompoundDrawablePadding()
                    + action.getPaint().measureText(title);
                check(Math.abs(action.getWidth() - 2 * action.getPaddingStart() - content) <= ui.dp(2),
                    "次按钮图标与文字未一起居中");
            }
            if (horizontal) check(action.getLineCount() == 1 && action.getHeight() == submit.getHeight(),
                "并排按钮标题换行或高度与解锁不一致");
        }
    }

    /** 仅渲染手动创建的合成页面，不读取用户窗口，也不捕获口令或实际文件名。 */
    static void renderFixture(Activity screen, View card, String name) throws java.io.IOException {
        var image = android.graphics.Bitmap.createBitmap(card.getWidth() / 2, card.getHeight() / 2,
            android.graphics.Bitmap.Config.ARGB_8888);
        android.graphics.Canvas canvas = new android.graphics.Canvas(image);
        canvas.scale(0.5f, 0.5f);
        card.draw(canvas);
        try (var output = screen.openFileOutput("fixture-" + name + ".png", Context.MODE_PRIVATE)) {
            image.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, output);
        } finally { image.recycle(); }
    }

    /** 旧库样本只在测试目录内构造，不依赖产品的新建流程。 */
    static Path legacyFixture(VaultLocations locations, String name) throws java.io.IOException {
        return Files.createDirectories(locations.directory()).resolve(name + ".gsync");
    }

    /** 在实际窗口中点选和取消，验证底部面板仍受安全窗口保护，不应改变当前库。 */
    private void checkLandingSheets(MainActivity screen, String current) throws Exception {
        untilUi("打开本地保险库列表", () -> {
            if (current == null) return clickButton("打开保险库");
            View label = visible(TextView.class, "切换");
            return label != null && ((View)label.getParent()).performClick();
        });
        dismissLandingSheet("打开保险库");
        // 拦截并取消系统选择器，确保不经过应用目录菜单，也不直接进入表单。
        var monitor = addMonitor(new android.content.IntentFilter(Intent.ACTION_OPEN_DOCUMENT_TREE),
            new ActivityResult(Activity.RESULT_CANCELED, null), true);
        try {
            untilUi("新建保险库入口", () -> clickButton("新建保险库"));
            check(checkMonitorHit(monitor, 1), "未直接打开系统目录选择器");
        } finally { removeMonitor(monitor); }
        waitForIdleSync();
        runOnMainSync(() -> {
            check(visible(Button.class, "创建") == null, "取消选址后仍进入新建表单");
            screen.createLocal(name -> { throw new AssertionError("取消表单不应生成位置"); });
        });
        dismissLandingSheet("确认主密码");
        untilUi("连接入口", () -> clickButton("连接服务器"));
        // 服务器登录和保险库解锁是两套凭据，检查字段和提示的对应关系，不读取实际输入。
        untilUi("连接服务器表单", () -> {
            var remember = (android.widget.Switch)visible(android.widget.Switch.class, "记住用户名和密码");
            if (remember == null || remember.getWidth() == 0) return false;
            View form = remember.getRootView();
            // 首次填写时显示操作提示，与已填写地址的文字颜色区分，不预填示例 URL。
            checkFieldHint(form, "服务器地址", "请输入服务器地址");
            EditText address = form.findViewById(find(form, TextView.class, "服务器地址").getLabelFor());
            check(address.length() == 0 && address.getCurrentHintTextColor() != address.getCurrentTextColor(),
                "服务器地址不应预填，提示和正文颜色应有区别");
            checkFieldHint(form, "用户名", "请输入用户名");
            checkFieldHint(form, "密码", "请输入密码");
            ViewGroup fields = (ViewGroup)remember.getParent();
            View password = form.findViewById(find(fields, TextView.class, "密码").getLabelFor());
            View passwordRow = (View)password.getParent();
            check(fields.indexOfChild(passwordRow) + 1 == fields.indexOfChild(remember)
                && fields.indexOfChild(remember) < fields.indexOfChild(find(fields, TextView.class, "解锁保险库")),
                "记住登录信息不能放在保险库主密码下方");
            int touchHeight = Math.round(48 * remember.getResources().getDisplayMetrics().density);
            check(remember.getWidth() == passwordRow.getWidth() && remember.getHeight() >= touchHeight,
                "记住登录信息应占据整行，保留足够的点击高度");
            check(find(form, Button.class, "显示服务器密码").getWidth() >= touchHeight
                && find(form, Button.class, "显示主密码或恢复密钥").getWidth() >= touchHeight, "显隐按钮触控区过小");
            // 记住凭据必须由用户主动选择，回环失败测试前恢复默认关闭。
            check(!remember.isChecked(), "记住登录信息应默认关闭");
            remember.performClick();
            check(remember.isChecked(), "记住登录信息无法开启");
            remember.performClick();
            checkFieldHint(form, "解锁保险库", "主密码或恢复密钥");
            return true;
        });
        if (current == null) ServerLoginUiTest.verifyRetry(this);
        dismissLandingSheet("服务器地址");
        untilUi("取消后保留首屏", () -> visible(TextView.class, current == null ? "打开保险库" : current) != null);
    }

    private static void checkFieldHint(View form, String label, String hint) {
        View title = find(form, TextView.class, label);
        check(title != null && form.findViewById(title.getLabelFor()) instanceof EditText field
            && hint.contentEquals(field.getHint()), "连接表单提示错误：" + label);
    }

    private void dismissLandingSheet(String label) {
        untilUi("检查底部面板 " + label, () -> {
            View cancel = visible(Button.class, "取消");
            if (cancel == null || cancel.getWidth() == 0) return false;
            View window = cancel.getRootView();
            if (find(window, TextView.class, label) == null) return false;
            var params = (android.view.WindowManager.LayoutParams)window.getLayoutParams();
            check((params.gravity & android.view.Gravity.VERTICAL_GRAVITY_MASK) == android.view.Gravity.BOTTOM,
                "面板未在屏幕底部");
            check((params.flags & android.view.WindowManager.LayoutParams.FLAG_SECURE) != 0, "面板缺少截屏保护");
            return cancel.performClick();
        });
        untilUi("返回首屏", () -> visible(Button.class, "取消") == null);
    }

    /** 切换到不完整的文件仍允许重试，文件随后消失时仅撤销临时选择，原库应能继续解锁。 */
    private void checkMissingSelection(VaultLocations locations, Path previous) throws Exception {
        Path other = Files.createTempFile(locations.directory(), "missing-", ".gsync");
        String label = VaultLocations.label(other.toString()).name();
        try {
            untilUi("打开切换列表", () -> {
                View switcher = visible(TextView.class, "切换");
                return switcher != null && ((View)switcher.getParent()).performClick();
            });
            untilUi("选择临时文件", () -> {
                var list = (android.widget.ListView)visible(android.widget.ListView.class, null);
                if (list == null) return false;
                for (int i = 0; i < list.getCount(); i++) {
                    if (label.equals(list.getItemAtPosition(i))) return list.performItemClick(null, i, i);
                }
                return false;
            });
            submitLocalUnlock(label);
            untilUi("文件不完整仍可重试", () -> visible(TextView.class, "文件内容不完整，请检查所选文件。") != null
                && visible(TextView.class, label) != null && visible(Button.class, "解锁") != null);
            Files.delete(other);
            submitLocalUnlock(label);
            untilUi("文件失效后静默回到上次打开的库", () ->
                visible(TextView.class, VaultLocations.label(previous.toString()).name()) != null);
            check(previous.toString().equals(locations.recent()), "切换失败覆盖了有效的最近位置");
        } finally {
            Files.deleteIfExists(other);
        }
    }

    private void submitLocalUnlock(String label) {
        untilUi("提交本地解锁", () -> {
            EditText password = (EditText)visible(EditText.class, null);
            if (password == null || visible(TextView.class, label) == null) return false;
            password.setText("ui-fixture");
            return clickButton("解锁");
        });
    }

    /** 启动时清除已不存在的最近库；通过实际首屏打开有效库并锁定后保留该位置。 */
    private void checkLanding(Context app) throws Exception {
        VaultLocations locations = new VaultLocations(app);
        Path file = legacyFixture(locations, "ui-"+java.util.UUID.randomUUID());
        String previous = locations.recent();
        String name = VaultLocations.label(file.toString()).name();
        check(!locations.missing("https://example.test/dav/"), "不应清理远端位置");
        check(!locations.missing("content://invalid.test/document/unknown"), "授权不可用不能视为文件缺失");
        String stale = legacyFixture(locations, "absent-" + java.util.UUID.randomUUID()).toString();
        // 只验证位置编码，不向真实文档提供方写入测试数据。
        var tree = android.provider.DocumentsContract.buildTreeDocumentUri("example.test", "primary:Documents");
        check(VaultLocations.label(locations.newLocation(tree, "样本")).name().equals("样本"), "未保留库名");
        try {
            locations.newLocation(null, "样本");
            throw new AssertionError("未选目录时仍生成了保险库位置");
        } catch (org.gcsa.pbsync.VaultException expected) { /* 缺少目录必须拒绝。 */ }
        try (var fixture=SqlVault.create(app,file,"ui-fixture".toCharArray())) {
            locations.remember(stale);
        }
        Activity screen=startActivitySync(new Intent(app,MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        try {
            untilUi("启动清除失效记录", () -> locations.recent().isEmpty() && visible(Button.class, "打开保险库") != null);
            checkLandingSheets((MainActivity)screen, null);
            WelcomeUiTest.checkGenerator(this, app);
            check(locations.recent().isEmpty(), "取消欢迎页操作或生成密码写入了最近记录");
            AtomicReference<Throwable> problem = new AtomicReference<>();
            runOnMainSync(() -> {
                try {
                    verifyUnlockWidths(screen);
                    WelcomeUiTest.checkLayout(screen, options.containsKey("render"));
                    verifyLockedHome(screen.getWindow().getDecorView(), false);
                    locations.remember(file.toString());
                    ((MainActivity)screen).show();
                } catch (Throwable failure) { problem.set(failure); }
            });
            if (problem.get() != null) throw new AssertionError(problem.get());
            waitForIdleSync();
            checkLandingSheets((MainActivity)screen, name);
            checkMissingSelection(locations, file);
            runOnMainSync(()->{
                try {
                    View root=screen.getWindow().getDecorView();
                    verifyLockedHome(root,true);
                    check(find(root,TextView.class,name)!=null && find(root,TextView.class,file.toString())==null, "最近库名显示错误");
                    check(find(root, Button.class, "解锁") != null, "最近位置缺少解锁操作");
                    EditText password = (EditText)find(root, EditText.class, null);
                    password.setText("ui-fixture");
                    password.setSelection(1,4);
                    View eye=find(root,Button.class,"显示主密码或恢复密钥");
                    check(eye!=null && eye.performClick() && password.getTransformationMethod()==null,"主密码或恢复密钥未显示");
                    check(password.getSelectionStart()==1 && password.getSelectionEnd()==4,"显隐丢失选区");
                    check(eye.performClick() && password.getTransformationMethod()!=null,"主密码或恢复密钥未遮盖");
                    View form = find(root, Button.class, "解锁");
                    int height = form.getHeight();
                    password.onEditorAction(android.view.inputmethod.EditorInfo.IME_ACTION_DONE);
                    // 在同一 UI 回调中检查提交帧，任务完成快慢不影响验收。
                    View spinner = find((View)form.getParent(), android.widget.ProgressBar.class, null);
                    check(spinner != null && spinner.isShown() && ((Button)form).length() == 0
                        && "正在解锁…".contentEquals(form.getContentDescription()) && form.isShown()
                        && form.getHeight() == height, "解锁进度未保留原按钮");
                    check(password.isShown() && password.length() == 0 && !password.isEnabled()
                        && !form.isEnabled() && !eye.isEnabled(), "验证时凭据未清空或允许重复操作");
                    for (String title : new String[]{"新建保险库", "连接服务器"}) {
                        View action = find(root, Button.class, title);
                        check(action != null && action.isShown() && !action.isEnabled(), "验证时底部入口移位或仍可点击");
                    }
                } catch(Throwable t) { problem.set(t); }
            });
            if(problem.get()!=null) throw new AssertionError(problem.get());
            // 软件模拟器上的口令派生可能跨越多帧；分别等待解锁完成和锁定返回。
            untilUi("最近保险库完成解锁",90000,()->visible(Button.class,"锁定")!=null);
            untilUi("锁定后回到原位置",()->{
                clickButton("锁定");
                if (visible(Button.class,"解锁")==null || visible(TextView.class,name)==null) return false;
                verifyLockedHome(screen.getWindow().getDecorView(), true);
                return true;
            });
            // 首屏已显示后再删除文件，提交时仍须静默回到欢迎页，不能先把系统异常交给状态栏。
            Files.delete(file);
            submitLocalUnlock(name);
            untilUi("解锁时原文件失效", () -> {
                if (!locations.recent().isEmpty() || visible(Button.class, "打开保险库") == null) return false;
                verifyLockedHome(screen.getWindow().getDecorView(), false);
                return true;
            });
        } finally {
            runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }
    // 等待可交互的下一帧；直接访问专用模拟器中的合成表单，不截图或记录文本。
    void untilUi(String label, java.util.function.BooleanSupplier action) {
        untilUi(label, 12000, action);
    }

    // 软件模拟器执行真实密钥派生可能跨过普通 UI 操作的期限。生产参数保持与设备一致。
    void untilUi(String label, long timeoutMillis, java.util.function.BooleanSupplier action) {
        long end=android.os.SystemClock.elapsedRealtime()+timeoutMillis;
        while(android.os.SystemClock.elapsedRealtime()<end) {
            boolean[] completed={false};
            AtomicReference<Throwable> failure=new AtomicReference<>();
            runOnMainSync(()->{
                try { completed[0]=action.getAsBoolean(); }
                catch(Throwable error){ failure.set(error); }
            });
            if(failure.get()!=null) throw new AssertionError(label,failure.get());
            if(completed[0]) return;
            android.os.SystemClock.sleep(50);
        }
        // 超时只记录预定义的界面状态，便于区分创建失败和展示失败，避免把凭据带入日志。
        var states = new java.util.ArrayList<String>();
        runOnMainSync(() -> {
            for (String state : new String[]{"Gsync","切换","新建保险库","创建","正在创建保险库",
                    "锁定","我已保存","复制","文件已保存","操作未完成，请检查文件、网络或主密码。"}) {
                if (visible(TextView.class,state) != null) states.add(state);
            }
        });
        throw new AssertionError(label + " " + states);
    }

    static View visible(Class<?> type,String label) {
        for(View window:android.view.inspector.WindowInspector.getGlobalWindowViews()) {
            View view=find(window,type,label);
            if(view!=null && view.isShown()) return view;
        }
        return null;
    }
    /** 文字、卡片和系统菜单共享点击路径。原生菜单由 ListView 分发行操作。 */
    static boolean clickAction(View action) {
        while (action != null && !action.isClickable()) {
            if (action.getParent() instanceof android.widget.ListView list) {
                int position = list.getPositionForView(action);
                return position >= 0 && list.performItemClick(action, position, list.getItemIdAtPosition(position));
            }
            action = action.getParent() instanceof View parent ? parent : null;
        }
        return action != null && action.isEnabled() && action.performClick();
    }

    private static boolean clickButton(String label) {
        View view=visible(Button.class,label);
        return view!=null && view.performClick();
    }

    /** 真实账号编辑器的眼睛与密码同行，切换后保留原文和选区，重新打开编辑器时默认遮盖。 */
    private void checkPasswordEditor(Context app) throws Exception {
        VaultLocations locations = new VaultLocations(app);
        String previous = locations.recent();
        Path file = legacyFixture(locations, "detail-" + java.util.UUID.randomUUID());
        Activity screen = null;
        try {
            try (var fixture = SqlVault.create(app, file, "editor-fixture".toCharArray())) { locations.remember(file.toString()); }
            screen = startActivitySync(new Intent(app, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            untilUi("打开临时保险库", () -> {
                EditText field = (EditText)visible(EditText.class,null);
                if (field == null) return false;
                field.setText("editor-fixture");
                return clickButton("解锁");
            });
            untilUi("切换密码库", 90000, () -> {
                View nav = visible(android.widget.LinearLayout.class,"密码库");
                while (nav != null && !nav.isClickable()) nav = nav.getParent() instanceof View p ? p : null;
                return nav != null && nav.performClick() && visible(Button.class,"新增账号") != null;
            });
            for (int attempt = 0; attempt < 2; attempt++) {
                untilUi("打开账号编辑器", () -> {
                    if (visible(Button.class,"保存") != null) return true;
                    clickButton("新增账号");
                    return false;
                });
                boolean discard = attempt == 0;
                untilUi("密码行显隐", () -> {
                    View save = visible(Button.class, "保存");
                    View root = save.getRootView();
                    var label = (TextView)find(root,TextView.class,"密码");
                    EditText password = root.findViewById(label.getLabelFor());
                    View eye = ((ViewGroup)password.getParent()).getChildAt(1);
                    check(password.getTransformationMethod() != null && "显示密码".contentEquals(eye.getContentDescription()), "初始密码未遮盖");
                    password.setText("fixture-only"); password.setSelection(2,4);
                    eye.performClick();
                    check(password.getTransformationMethod() == null && "隐藏密码".contentEquals(eye.getContentDescription()), "未展开密码");
                    check(password.getSelectionStart() == 2 && password.getSelectionEnd() == 4, "密码选区丢失");
                    eye.performClick();
                    check(password.getTransformationMethod() != null && "fixture-only".contentEquals(password.getText()), "隐藏更改了密码");
                    // 撤销到原值直接返回。仍有修改时先检查标题校验，再验证系统返回不会销毁草稿。
                    if (!discard) {
                        password.getText().clear();
                        return visible(TextView.class, "返回列表").performClick();
                    }
                    save.performClick();
                    EditText title = root.findViewById(find(root, TextView.class, "标题").getLabelFor());
                    check(title.hasFocus() && title.getError() != null, "空标题未定位到字段");
                    title.setText("测试账号");
                    title.onEditorAction(android.view.inputmethod.EditorInfo.IME_ACTION_NEXT);
                    check(root.findViewById(find(root, TextView.class, "网址").getLabelFor()).hasFocus(),
                        "键盘下一项未按顺序定位");
                    root.dispatchKeyEvent(new android.view.KeyEvent(android.view.KeyEvent.ACTION_DOWN, android.view.KeyEvent.KEYCODE_BACK));
                    root.dispatchKeyEvent(new android.view.KeyEvent(android.view.KeyEvent.ACTION_UP, android.view.KeyEvent.KEYCODE_BACK));
                    return true;
                });
                if (discard) {
                    untilUi("系统返回保留草稿", () -> clickButton("继续编辑"));
                    untilUi("继续编辑后保留密码", () -> {
                        View close = visible(TextView.class, "返回列表");
                        if (close == null || !close.hasWindowFocus()) return false;
                        View root = close.getRootView();
                        EditText password = root.findViewById(find(root, TextView.class, "密码").getLabelFor());
                        check("fixture-only".contentEquals(password.getText()), "继续编辑丢失草稿");
                        return close.performClick();
                    });
                    untilUi("确认放弃", () -> clickButton("放弃更改"));
                }
                untilUi("关闭编辑器", () -> visible(Button.class,"保存") == null);
            }
        } finally {
            if (screen != null) runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }

    private void checkCreationKey(Context app) throws Exception {
        VaultLocations locations=new VaultLocations(app);
        String previous=locations.recent(), name="creation-"+java.util.UUID.randomUUID();
        Path file=legacyFixture(locations, name);
        Activity screen=startActivitySync(new Intent(app,MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        AtomicReference<String> material=new AtomicReference<>();
        try {
            // 恢复密钥测试使用隔离样本，不申请用户目录权限。
            runOnMainSync(() -> ((MainActivity)screen).createLocal(input -> {
                check(name.equals(input), "新建表单未传递文件名");
                return file.toString();
            }));
            untilUi("提交创建表单",()->{
                View create=visible(Button.class,"创建");
                if(create==null) return false;
                View root=create.getRootView();
                String[] labels={"文件名","主密码","确认主密码"};
                for(String label:labels) {
                    TextView title=(TextView)find(root,TextView.class,label);
                    ((EditText)root.findViewById(title.getLabelFor())).setText(label.equals("文件名") ? name : "ui-fixture");
                }
                return create.performClick();
            });
            untilUi("新建后展示恢复材料",90000,()->{
                View saved=visible(Button.class,"我已保存");
                if(saved==null) return false;
                // 原生选择菜单会绕过敏感剪贴板；只使用专门的复制按钮。
                TextView value = (TextView)find(saved.getRootView(), TextView.class, "保险库恢复密钥");
                check(value != null && value.length() == 44 && !value.isTextSelectable(), "密钥展示或复制边界错误");
                material.set(value.getText().toString());
                check(material.get()!=null,"没有可保存的 32 字节恢复密钥");
                return true;
            });
            verifyKeyActions(screen, material.get());
            untilUi("确认已保存", () -> clickButton("我已保存"));
            untilUi("锁定创建的保险库",()->clickButton("锁定"));
            untilUi("恢复密钥解锁",()->{
                EditText input=(EditText)visible(EditText.class,null);
                if(input==null || visible(Button.class,"解锁")==null) return false;
                check(visible(android.widget.CheckBox.class,"使用恢复密钥")==null,"解锁仍需选择模式");
                input.setText(material.get());
                return clickButton("解锁");
            });
            untilUi("恢复后可访问保险库",()->visible(Button.class,"锁定")!=null);
            untilUi("进入同步设置",()->{
                View nav=visible(android.widget.LinearLayout.class,"同步");
                while(nav!=null && !nav.isClickable()) nav=nav.getParent() instanceof View p ? p:null;
                return nav!=null && nav.performClick();
            });
            untilUi("补存密钥入口", () -> {
                View label = visible(TextView.class, "保存恢复密钥");
                return label != null && ((View)label.getParent().getParent()).performClick();
            });
            untilUi("复验主密码",()->{
                EditText input=(EditText)visible(EditText.class,null);
                if(input==null) return false;
                input.setText("ui-fixture"); return clickButton("验证");
            });
            untilUi("补存得到原密钥",90000,()->{
                View saved=visible(Button.class,"我已保存");
                if(saved==null) return false;
                check(find(saved.getRootView(),TextView.class,material.get())!=null,"补存返回了不同密钥");
                check(visible(Button.class,"复制") != null && visible(Button.class,"保存到文件") != null, "补存缺少导出操作");
                return saved.performClick();
            });
        } finally {
            material.set(null);
            runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }

    /** 分别验证应用构造的标记与系统实际回读结果。同步工具可能重写同文剪贴板，失败日志不含凭据。 */
    static boolean checkSensitiveCopy(Context app, String button, String label, String expected) {
        String flag = android.content.ClipDescription.EXTRA_IS_SENSITIVE;
        var metadata = LibraryUi.sensitiveClip(label, "fixture").getDescription().getExtras();
        check(metadata != null && metadata.getBoolean(flag), "应用生成的剪贴板缺少敏感标记");
        var clipboard = app.getSystemService(android.content.ClipboardManager.class);
        if (!clickButton(button)) return false;
        try {
            var clip = clipboard.getPrimaryClip();
            check(clip != null && expected.contentEquals(clip.getItemAt(0).getText()), "复制内容与预览不一致");
            var description = clip.getDescription();
            check(label.equals(description.getLabel()), "剪贴板来源标签已改变，请隔离模拟器剪贴板同步");
            var extras = description.getExtras();
            check(extras != null && extras.getBoolean(flag), "系统回读缺少敏感标记，请检查剪贴板同步");
            return true;
        } finally { clipboard.clearPrimaryClip(); }
    }

    /** 用专用模拟器的剪贴板和临时文档验证两个按钮；取消或文档不可写时仍可重试。 */
    private void verifyKeyActions(Activity app, String key) throws Exception {
        untilUi("显式复制完整密钥", () -> checkSensitiveCopy(app, "复制", "恢复密钥", key));
        var values = new android.content.ContentValues();
        values.put(android.provider.MediaStore.MediaColumns.DISPLAY_NAME, "pbsync-test-" + java.util.UUID.randomUUID() + ".txt");
        values.put(android.provider.MediaStore.MediaColumns.MIME_TYPE, "text/plain");
        var resolver = app.getContentResolver();
        var file = resolver.insert(android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
        check(file != null, "测试文档创建失败");
        try {
            cancelInSystemPicker(app,key);
            pickExport(Activity.RESULT_OK, android.net.Uri.parse("content://invalid.pbsync.test/absent"));
            untilUi("失败可重试", () -> visible(TextView.class,"保存失败，请检查目标位置后重试") != null);
            pickExport(Activity.RESULT_OK, file);
            untilUi("导出成功", () -> visible(TextView.class,"文件已保存") != null);
            try (var input = resolver.openInputStream(file)) {
                check(input != null && java.util.Arrays.equals(input.readAllBytes(), key.getBytes(java.nio.charset.StandardCharsets.UTF_8)),
                    "TXT 与显示的密钥不同");
            }
        } finally { resolver.delete(file, null, null); }
    }

    /** 真实文件选择器会让应用转入后台，取消后须先解锁同一保险库才能再次看到密钥。 */
    private void cancelInSystemPicker(Activity app,String key) {
        untilUi("打开系统文件选择器", () -> clickButton("保存到文件"));
        cancelDocumentPicker(app, key);
        untilUi("解锁后仍能保存", () -> visible(Button.class,"保存到文件") != null);
    }

    /** 等待真正的系统文档界面，确保覆盖了宿主离开前台的场景。 */
    void awaitDocumentPicker() {
        var automation = getUiAutomation();
        long deadline = android.os.SystemClock.elapsedRealtime() + 45000;
        boolean opened = false;
        while (android.os.SystemClock.elapsedRealtime() < deadline) {
            var root = automation.getRootInActiveWindow();
            if (root != null && String.valueOf(root.getPackageName()).endsWith(".documentsui")) { opened = true; break; }
            android.os.SystemClock.sleep(100);
        }
        check(opened, "未进入系统文件选择器");
    }

    void dismissDocumentPicker() {
        var automation = getUiAutomation();
        // DocumentsUI 会恢复上次的子目录。一次返回可能只收起键盘或上移一层，绝不能在应用内追加返回。
        long cancelDeadline = android.os.SystemClock.elapsedRealtime() + 20000;
        while (android.os.SystemClock.elapsedRealtime() < cancelDeadline) {
            var root = automation.getRootInActiveWindow();
            if (root == null) { android.os.SystemClock.sleep(100); continue; }
            if (!String.valueOf(root.getPackageName()).endsWith(".documentsui")) break;
            check(automation.performGlobalAction(android.accessibilityservice.AccessibilityService.GLOBAL_ACTION_BACK), "无法取消选址");
            android.os.SystemClock.sleep(700);
        }
    }

    /** 导出仍须清空原窗口，取消后只在原库重新解锁时恢复调用方。 */
    void cancelDocumentPicker(Activity app, String key) {
        awaitDocumentPicker();
        untilUi("文件选择器覆盖后宿主已清空", () -> {
            ViewGroup content = app.findViewById(android.R.id.content);
            return content.getChildCount() == 1 && content.getChildAt(0) instanceof ViewGroup page
                && page.getChildCount() == 0 && visible(Button.class, "我已保存") == null;
        });
        dismissDocumentPicker();
        untilUi("返回后须解锁", () -> {
            if (visible(EditText.class,null)==null || visible(Button.class,"解锁")==null) return false;
            check(visible(Button.class,"我已保存") == null, "在锁定界面展示了密钥");
            ((EditText)visible(EditText.class,null)).setText(key);
            return clickButton("解锁");
        });
    }

    // 替系统选择器注入结果；真实 Activity 回调和 ContentResolver 完成实际文档写入。
    private void pickExport(int code, android.net.Uri target) {
        var filter = new android.content.IntentFilter(Intent.ACTION_CREATE_DOCUMENT);
        filter.addCategory(Intent.CATEGORY_OPENABLE);
        try { filter.addDataType("text/plain"); }
        catch (android.content.IntentFilter.MalformedMimeTypeException error) { throw new AssertionError(error); }
        var monitor = addMonitor(filter, new ActivityResult(code, target == null ? null : new Intent().setData(target)), true);
        try {
            untilUi("打开文本保存选择器", () -> clickButton("保存到文件"));
            check(checkMonitorHit(monitor, 1), "未使用系统文本文档选择器");
        } finally { removeMonitor(monitor); }
    }

    /** 通过真正的 Android Intent 和 MIME 映射核对保存框参数，文件类型匹配不能改写原名。 */
    private static void checkAttachmentExport(String storedName, String title, String mime) {
        Intent intent = VaultFileActions.exportIntent(storedName);
        check(Intent.ACTION_CREATE_DOCUMENT.equals(intent.getAction()) && intent.hasCategory(Intent.CATEGORY_OPENABLE),
            "导出附件未使用系统保存框");
        check(title.equals(intent.getStringExtra(Intent.EXTRA_TITLE)), "附件默认文件名错误");
        check(mime.equals(intent.getType()), "附件导出类型与扩展名不匹配");
    }

    /** 在临时备份上测试同名附件、过期确认、缺失 ID 和历史引用，不改变跨端验收的源库。 */
    private static void checkAttachmentRemoval(SpaceSession session, String item, String original, byte[] bytes) throws Exception {
        var before = session.draft(item);
        int initial = session.attachments(item).length();
        session.attach(item, null, "Android.bin", new byte[]{3, 7});
        var duplicate = session.attachments(item).getJSONObject(initial);
        String added = duplicate.getString("id");
        String version = session.draft(item).version();
        SqlVault store = (SqlVault) session.storage();
        long generation = store.generation();
        for (String[] invalid : new String[][]{{original, before.version()}, {original, ""}, {item, version}}) {
            try {
                session.removeAttachment(item, invalid[0], invalid[1]);
                throw new AssertionError("附件删除未拒绝过期或无效选择");
            } catch (org.gcsa.pbsync.VaultException expected) {
                check(store.generation() == generation, "失败的删除发布了修订");
            }
        }
        session.removeAttachment(item, added, version);
        check(session.attachments(item).length() == initial && session.detail(item).equals(before.entry()),
            "删除附件改变了条目内容");
        check(java.util.Arrays.equals(bytes, session.attachment(item, original)), "误删同名附件");
        check(java.util.Arrays.equals(new byte[]{3, 7}, org.gcsa.pbsync.AttachmentBlocks.read(store, duplicate)),
            "历史版本引用的附件块被删除");
        try {
            session.attachment(item, added);
            throw new AssertionError("删除后仍能从当前条目读取附件");
        } catch (org.gcsa.pbsync.VaultException expected) {
            check(store.generation() == generation + 1, "删除应只产生一次修订");
        }
    }

    /** 验证 Windows 生成的分页索引和附件块，替换一个块后导出，再从加密备份读回。 */
    private void checkFeatures(Context context,SpaceSession session,Path run,boolean windows) throws Exception {
        session.select(true);
        var store=session.storage();
        if(windows) {
            var folder=store.folders().stream().filter(e->e.title().equals("Paged folder")).findFirst().orElseThrow();
            var first=session.directory(folder.id(),null,64);
            var next=session.directory(folder.id(),first.get(63),64);
            check(first.size()==64 && next.size()==39,"Android 读取 Windows 目录分页失败");
            java.util.HashSet<String> seen=new java.util.HashSet<>();
            for(var row:first) seen.add(row.id());
            for(var row:next) check(seen.add(row.id()),"跨页重复");
        }
        session.select(false);
        if(!windows) session.save(null,"login","attachment sample","https://moved.example.test:8443/","user","pass","",null);
        var matches=store.site("https://moved.example.test:8443");
        check(matches.size()==1 && store.site("https://moved.example.test").isEmpty(),"站点索引范围错误");
        var id=matches.get(0).id();
        if(windows) {
            var p=session.attachments(id).getJSONObject(0);
            var old=session.attachment(id,p.getString("id"));
            check(old.length==524301 && old[262149]==(0x64^7),"Windows 附件未能解密");
        }
        byte[] bytes=new byte[262161]; java.util.Arrays.fill(bytes,(byte)73);
        // 替换时沿用附件 ID，保存框必须使用当前修订的名称，不能复用旧扩展名。
        session.attach(id,null,"周末 行程.v2.PDF",bytes);
        var parts=session.attachments(id);
        var part=parts.getJSONObject(parts.length()-1);
        checkAttachmentExport(part.getString("name"), "周末 行程.v2.PDF", "application/pdf");
        String aid=part.getString("id");
        String prior = session.draft(id).version();
        bytes[4]=7; session.attach(id,aid,"Android.bin",bytes);
        boolean stale = false;
        try { session.attachment(false, id, aid, prior); }
        catch (org.gcsa.pbsync.VaultException changed) { stale = true; }
        check(stale, "旧菜单仍可预览被替换的附件");
        check(java.util.Arrays.equals(bytes, session.attachment(false, id, aid, session.draft(id).version())),
            "当前附件的读取结果不一致");
        var after=session.attachments(id).getJSONObject(parts.length()-1);
        checkAttachmentExport(after.getString("name"), "Android.bin", "application/octet-stream");
        check(part.getJSONArray("chunks").getJSONObject(1).getString("ref").equals(
            after.getJSONArray("chunks").getJSONObject(1).getString("ref")),"Android 重写了未变化的块");

        checkAttachmentExport("备份.tar.gsyncfixture", "备份.tar.gsyncfixture", "application/octet-stream");
        checkAttachmentExport("README", "README", "application/octet-stream");
        // 兼容跨端导入的路径，不能把目录、控制字符或上级目录标记交给保存框。
        checkAttachmentExport("../目录\\照片\n1.png", "照片_1.png", "image/png");
        checkAttachmentExport("目录/..", "附件", "application/octet-stream");
        Path backup=run.resolve("export.gsync");
        try {
            SqlVault.backup(context,store,backup,"android-backup".toCharArray(),false);
            try(var restored=new SpaceSession(SqlVault.open(backup,"android-backup".toCharArray(),null),run,false)) {
                check(java.util.Arrays.equals(bytes,restored.attachment(id,aid)),"Android 备份缺少附件");
                long[] counts={0,0};
                store.visitHistory((b,c,r)->counts[0]++);
                restored.storage().visitHistory((b,c,r)->counts[1]++);
                check(counts[0]==counts[1],"Android 备份遗漏历史");
                checkAttachmentRemoval(restored, id, aid, bytes);
            }
        } finally { Files.deleteIfExists(backup); }
    }

    @Override public void onStart() {
        Bundle report = new Bundle();
        try {
            Context app = getTargetContext();
            if (options.containsKey("preview")) {
                AttachmentPreviewTest.verify(app);
                AttachmentPageTest.verify(this, app, options.containsKey("render"));
                report.putString("verification", "preview-passed");
                finish(Activity.RESULT_OK, report);
                return;
            }
            if (options.containsKey("davProbe")) {
                ServerLoginUiTest.checkEndpoint(options.getString("davProbe"));
                report.putString("verification", "dav-endpoint-passed");
                finish(Activity.RESULT_OK, report);
                return;
            }
            if (options.containsKey("detail")) {
                checkPasswordEditor(app);
                report.putString("verification","detail-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            if(options.containsKey("recovery")) {
                checkCreationKey(app);
                report.putString("verification","recovery-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            if (options.containsKey("assistant")) {
                new AssistantUiTest(this, app).verify(options.containsKey("render"), options.containsKey("ime"));
                report.putString("verification", "assistant-passed");
                finish(Activity.RESULT_OK, report);
                return;
            }
            if(options.containsKey("landing")) {
                checkLanding(app);
                report.putString("verification","landing-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            Path root = app.getCacheDir().toPath();
            Path run = Files.createTempDirectory(root, "interop-");
            if (options.containsKey("syncUi")) {
                new TestSyncUi(this).verify(app, run, options.getString("syncUi"), options.containsKey("render"));
                report.putString("verification", "sync-ui-passed");
                finish(Activity.RESULT_OK, report);
                return;
            }
            if (options.containsKey("documents") || options.containsKey("syncServer")) {
                if (options.containsKey("documents")) TestVaultSync.documents(app, run);
                if (options.containsKey("syncServer")) TestVaultSync.exchange(app, run, options.getString("syncServer"));
                report.putString("verification", "sync-passed");
                finish(Activity.RESULT_OK, report);
                return;
            }
            boolean remote = options.containsKey("server");
            if(options.containsKey("restoreServer")) {
                String address=options.getString("restoreServer");
                // 由 Android 产生完整历史并发布到空服务目录，再交给独立 Windows 客户端解密。
                Path local=run.resolve("source.gsync");
                try(var source=new SpaceSession(SqlVault.create(app,local,"restore-fixture".toCharArray()),run,false)) {
                    checkFeatures(app,source,run,false);
                    source.save(null,"login","Android remote","https://android.example.test/","android","device-test","",null);
                    RemoteVault.restore(new DavStorage(address,"fixture","fixture-only".toCharArray()),"fixture-master".toCharArray(),source.storage());
                    try(var reopened=new RemoteVault(new DavStorage(address,"fixture","fixture-only".toCharArray()),"fixture-master".toCharArray())) {
                        long[] counts={0,0};
                        source.storage().visitHistory((b,c,r)->counts[0]++);
                        reopened.visitHistory((b,c,r)->counts[1]++);
                        check(counts[0]==counts[1] && reopened.identity().equals(source.storage().identity()),"恢复遗漏身份或历史");
                    }
                } finally { Files.deleteIfExists(local); }
                report.putString("verification","remote-restore-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            if (remote) {
                String url = options.getString("server");
                DavStorage transport = new DavStorage(url, "fixture", "fixture-only".toCharArray());
                try (SpaceSession session = new SpaceSession(new RemoteVault(transport, "fixture-master".toCharArray()), run, true)) {
                    check(session.entries(false).stream().anyMatch(row -> row.title().equals("concurrent")), "远端收藏不匹配");
                    // Windows 创建的远端库在 Android 使用相同的材料校验清单；错误密钥不能打开它。
                    session.storage().verifyMasterPassword("fixture-master".toCharArray());
                    byte[] recovery=session.deviceKey();
                    try {
                        try(var same=new RemoteVault(transport,java.util.Base64.getEncoder().encodeToString(recovery).toCharArray())) {
                            check(same.identity().equals(session.storage().identity()),"恢复密钥打开了错误的远端库");
                        }
                        recovery[0]^=1;
                        boolean rejected=false;
                        try(var invalid=new RemoteVault(transport,java.util.Base64.getEncoder().encodeToString(recovery).toCharArray())) { }
                        catch(Exception expected) { rejected=true; }
                        check(rejected,"错误的远端恢复密钥获准访问");
                    } finally { java.util.Arrays.fill(recovery,(byte)0); }
                    checkFeatures(app,session,run,true);
                    session.save(null, "login", "Android remote", "https://android.example.test/", "android", "device-test", "", null);
                    check(session.entries(false).stream().anyMatch(row -> row.title().equals("Android remote")), "远端保存失败");
                }
                try (var files = Files.list(run)) {
                    check(files.allMatch(p -> p.getFileName().toString().matches("device-id(\\.lock)?")), "发现远端副本");
                }
            } else {
                Path original = root.resolve("windows-fixture.gsync");
                boolean windows = Files.exists(original);
                Path file = windows ? original : run.resolve("test.gsync");
                char[] password = (windows ? "测试口令" : java.util.Base64.getEncoder().encodeToString(new byte[32])).toCharArray();
                if (!windows) {
                    try (var created = SqlVault.create(app, file, password)) { check(created != null, "未能创建文件"); }
                    boolean duplicate=false;
                    try (var existing=SqlVault.create(app,file,"other".toCharArray())) { }
                    catch (java.io.IOException expected) { duplicate=true; }
                    check(duplicate,"重复创建覆盖了已有保险库");
                }
                try (SpaceSession session = new SpaceSession(SqlVault.unlock(file, password), run, true)) {
                    check(session.entries(false).size() >= 2, "系统文件夹缺失");
                    if (windows) check(session.entries(false).stream().anyMatch(row -> row.title().equals("changed bookmark")), "Windows 收藏不匹配");
                    session.select(false);
                    checkFeatures(app,session,run,windows);
                    if (windows) {
                        var row = session.entries(false).stream().filter(e -> e.title().equals("synthetic credential")).findFirst().get();
                        check(session.detail(row.id()).password().equals("synthetic-local-secret-80519"), "Windows 密码不匹配");
                    }
                    session.save(null,"login","Android local","https://android.example.test/","android","device-test","",null);
                }
                boolean refused = false;
                try (var invalid = SqlVault.open(file, "wrong".toCharArray(), null)) { }
                catch (Exception expected) { refused = true; }
                check(refused && Files.exists(file), "错误口令处理异常");
                try (SpaceSession session = new SpaceSession(SqlVault.unlock(file, password), run, false)) {
                    var row = session.entries(false).stream().filter(e -> e.title().equals("Android local")).findFirst().get();
                    check(session.detail(row.id()).password().equals("device-test"), "重开后密码不匹配");
                }
            }
            report.putString("verification", remote ? "direct-webdav-passed" : "local-vault-passed");
            finish(Activity.RESULT_OK, report);
        } catch (Throwable error) {
            report.putString("failure", android.util.Log.getStackTraceString(error));
            finish(Activity.RESULT_CANCELED, report);
        }
    }
}
