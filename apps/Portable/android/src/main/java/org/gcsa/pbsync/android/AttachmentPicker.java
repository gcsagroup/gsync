package org.gcsa.pbsync.android;

import android.app.Activity;
import android.app.KeyguardManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;

/** 仅在一次添加或下载附件期间保留原会话。所有状态限于主线程，不跨 Activity 重建或锁库。 */
final class AttachmentPicker extends BroadcastReceiver {
    static final int NEW_ACCOUNT = 40;
    static final int SAVED_ITEM = 41;
    static final int DOWNLOAD = 42;
    private static final long LIMIT_MS = 5 * 60_000L;

    private final Activity host;
    private final Intent intent;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable lock;
    private final long deadline = SystemClock.elapsedRealtime() + LIMIT_MS;
    final AttachmentSection target;
    final int request;

    // 下载与添加使用独立请求码，避免把写入目标当成导入来源。只有新增账号允许多选。
    AttachmentPicker(Activity host, AttachmentSection target, Intent saveAs, Runnable lock) {
        this.host = host;
        this.target = target;
        this.lock = lock;
        if (saveAs != null) {
            if (target == null || !Intent.ACTION_CREATE_DOCUMENT.equals(saveAs.getAction()))
                throw new IllegalArgumentException("下载附件需要原附件页和系统保存框。");
            request = DOWNLOAD;
            intent = saveAs;
        } else {
            request = target == null ? NEW_ACCOUNT : SAVED_ITEM;
            intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
            if (request == NEW_ACCOUNT) intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        }
    }

    /** 监听范围仅覆盖文件选择器。启动失败时不能留下可跳过下次后台锁定的状态。 */
    void launch() {
        IntentFilter filter = new IntentFilter(Intent.ACTION_SCREEN_OFF);
        filter.addAction(Intent.ACTION_CLOSE_SYSTEM_DIALOGS);
        if (Build.VERSION.SDK_INT >= 33) host.registerReceiver(this, filter, Context.RECEIVER_NOT_EXPORTED);
        else host.registerReceiver(this, filter);
        try {
            handler.postDelayed(lock, LIMIT_MS);
            host.startActivityForResult(intent, request);
        } catch (RuntimeException failure) {
            close();
            throw failure;
        }
    }

    /** 休眠或进程冻结可能延迟回调，恢复界面前再核对包含休眠时间的时钟与设备状态。 */
    boolean valid() {
        return !host.isFinishing() && !host.isChangingConfigurations()
            && SystemClock.elapsedRealtime() < deadline
            && host.getSystemService(PowerManager.class).isInteractive()
            && !host.getSystemService(KeyguardManager.class).isDeviceLocked();
    }

    @Override public void onReceive(Context context, Intent intent) {
        // 选择器已覆盖宿主时，回到桌面不会再触发宿主的 onStop。
        String reason = intent.getStringExtra("reason");
        if (Intent.ACTION_SCREEN_OFF.equals(intent.getAction()) || "homekey".equals(reason)
                || "recentapps".equals(reason)) lock.run();
    }

    /** 结果、超时、锁定和销毁共用一个清理入口，迟到的定时器不能影响后续解锁。 */
    void close() {
        handler.removeCallbacks(lock);
        host.unregisterReceiver(this);
    }
}
