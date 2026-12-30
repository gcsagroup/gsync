package org.gcsa.pbsync.android;

import android.os.Handler;
import android.os.Looper;
import java.util.Arrays;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.Consumer;
import org.gcsa.pbsync.DavStorage;
import org.gcsa.pbsync.RemoteVault;
import org.gcsa.pbsync.VaultException;
import org.gcsa.pbsync.VaultExchange;

/** 每次本地解锁独占一个同步通道。界面状态归主线程，网络与独立 SQLCipher 连接归串行队列。 */
final class WebDavSync implements AutoCloseable {
    private final SqlVault source;
    private final SyncBinding binding;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService io = Executors.newSingleThreadExecutor();
    private final Runnable tick = this::synchronize;
    private final java.util.function.Consumer<Boolean> update;
    private volatile boolean revoked;
    private boolean again;
    private long lastLocal = -1, lastRemote = -1;
    private boolean linked, busy;
    private Candidate pending;
    private String address = "", error = "";
    private long completed;

    WebDavSync(MainActivity app, SqlVault source, java.util.function.Consumer<Boolean> update) throws Exception {
        this.source = source;
        this.update = update;
        binding = new SyncBinding(app, source);
        linked = binding.exists();
        source.onChange(() -> main.post(this::edited));
        if (linked) main.post(tick);
    }

    boolean linked() { return linked; }
    boolean busy() { return busy; }
    String address() { return address; }
    String error() { return error; }
    long completed() { return completed; }

    private void edited() {
        if (revoked) return;
        if (busy) again = true;
        else if (!linked) return;
        else schedule(800);
    }

    private void schedule(long delay) {
        main.removeCallbacks(tick);
        main.postDelayed(tick, delay);
    }

    private interface Job { boolean run() throws Exception; }

    // 会话关闭后允许在途请求结束，但不再回调旧界面，也不再启动下一轮。
    private void start(Job job, Runnable success) {
        start(job, success, null);
    }

    // 首次探测的错误归仍在显示的表单。自动同步失败才显示在状态卡中并按原间隔重试。
    private void start(Job job, Runnable success, Consumer<String> formError) {
        main.removeCallbacks(tick);
        busy = true;
        error = "";
        update.accept(false);
        io.execute(() -> {
            try {
                boolean imported = job.run();
                main.post(() -> finish(imported, "", success, null));
            } catch (Exception failure) {
                String message = failure instanceof VaultException ? MainActivity.message(failure)
                    : formError != null ? ServerLoginFeedback.message(failure)
                    : failure instanceof javax.crypto.AEADBadTagException ? "无法验证同步信息，请检查主密码或恢复密钥，或重新连接。"
                    : "同步未完成，请检查网络、服务器和访问权限。";
                main.post(() -> finish(false, message, null, formError));
            }
        });
    }

    private void finish(boolean imported, String message, Runnable success, Consumer<String> formError) {
        if (revoked) return;
        busy = false;
        error = formError == null ? message : "";
        linked = binding.exists();
        if (success != null) success.run();
        else if (pending != null) cancel(pending);
        if (formError != null) formError.accept(message);
        if (linked) {
            if (message.isEmpty()) completed = System.currentTimeMillis();
            schedule(again ? 800 : message.isEmpty() ? 20000 : 30000);
        }
        again = false;
        update.accept(imported);
    }

    /** 只读探测与口令确认分开；关闭确认框时释放尚未保存的访问密码。 */
    final class Candidate implements AutoCloseable {
        final String user;
        final char[] login;
        final DavStorage dav;
        boolean existing;

        Candidate(String address, String user, char[] login) throws Exception {
            this.user = user;
            this.login = login;
            dav = new DavStorage(address, user, login, () -> revoked);
        }

        @Override public void close() { Arrays.fill(login, (char)0); }
    }

    /** 只读探测。接收任务后由通道清理凭据副本，失败在原表单重试，不把账号写入本机。 */
    boolean inspect(String url, String user, char[] login, Consumer<Candidate> confirm, Consumer<String> failed) {
        if (busy || linked || revoked) return false;
        try {
            Candidate candidate = new Candidate(url, user, login);
            pending = candidate;
            start(() -> {
                try {
                    candidate.existing = SyncTarget.inspect(candidate.dav, source.identity());
                    return false;
                } catch (Exception error) { candidate.close(); throw error; }
            }, () -> confirm.accept(candidate), failed);
        } catch (Exception failure) {
            Arrays.fill(login, (char)0);
            failed.accept(MainActivity.message(failure));
        }
        return true;
    }

    /** 只有撤回当前待确认的授权才可返回表单。确认后的凭据归后台任务，锁定后不再回调界面。 */
    boolean cancel(Candidate candidate) {
        if (pending != candidate) return false;
        pending = null;
        candidate.close();
        return !revoked;
    }

    /** 空目录再次探测并复验本地主密码。已存在的同源库必须先独立解锁，不能以本地文件覆盖。 */
    void confirm(Candidate candidate, char[] password) {
        if (busy || linked || revoked || candidate != pending) { Arrays.fill(password, (char)0); return; }
        pending = null;
        byte[] key = source.deviceKey();
        start(() -> {
            try (candidate; SqlVault local = open(key)) {
                if (!candidate.existing) {
                    local.verifyMasterPassword(password);
                    if (SyncTarget.inspect(candidate.dav, local.identity())) throw new VaultException("文件夹内容已更改，请重新连接。");
                    RemoteVault.restore(candidate.dav, password, local);
                }
                try (RemoteVault remote = new RemoteVault(candidate.dav, password)) {
                    return exchange(local, remote, candidate.dav.address(), candidate.user, candidate.login, -1);
                }
            } finally {
                Arrays.fill(password, (char)0);
                Arrays.fill(key, (byte)0);
            }
        }, () -> address = candidate.dav.address());
    }

    /** 与前台编辑使用不同连接，网络等待期间不持有编辑事务。 */
    private SqlVault open(byte[] key) throws Exception {
        if (revoked) throw new VaultException("保险库已锁定。");
        SqlVault local = source.parallel(key);
        if (local.identity().equals(source.identity())) return local;
        local.close();
        throw new VaultException("本地保险库已变化，请重新打开。");
    }

    void synchronize() {
        if (!linked || busy || revoked) return;
        byte[] key = source.deviceKey();
        start(() -> {
            try (SqlVault local = open(key)) {
                var saved = binding.read();
                byte[] remoteKey = (byte[])saved.get("key");
                char[] login = saved.getString("login").toCharArray();
                try {
                    String url = saved.getString("address"), user = saved.getString("user");
                    main.post(() -> { if (!revoked) address = url; });
                    DavStorage dav = new DavStorage(url, user, login, () -> revoked);
                    try (RemoteVault remote = new RemoteVault(dav, null, remoteKey)) {
                        return exchange(local, remote, url, user, login, saved.getLong("generation"));
                    }
                } finally {
                    Arrays.fill(remoteKey, (byte)0);
                    Arrays.fill(login, (char)0);
                }
            } finally { Arrays.fill(key, (byte)0); }
        }, null);
    }

    // 仅记住已确认的远端代次。交换期间新增的本地提交留给下一轮，不能将其误记为已上传。
    private boolean exchange(SqlVault local, RemoteVault remote, String url, String user,
                             char[] login, long floor) throws Exception {
        // 调用方为本轮新建的 RemoteVault 已在线读取清单，无需在开始交换前重复请求。
        long version = local.generation(), base = remote.snapshotGeneration();
        if (base < Math.max(lastRemote, floor)) throw new VaultException("服务器上的版本比上次更旧，请检查同步文件夹。");
        if (version == lastLocal && base == lastRemote) return false;
        boolean imported = VaultExchange.synchronize(local, remote, base);
        if (revoked) throw new VaultException("保险库已锁定。");
        // synchronize 在导入前已核对精确代次。再次刷新可能读到尚未交换的其他设备提交。
        long confirmed = remote.snapshotGeneration();
        if (confirmed != floor) {
            byte[] remoteKey = remote.deviceKey();
            try { binding.save(url, user, login, remoteKey, confirmed); }
            finally { Arrays.fill(remoteKey, (byte)0); }
        }
        lastLocal = version;
        lastRemote = confirmed;
        return imported;
    }

    void unlink() {
        if (!linked || busy || revoked) return;
        start(() -> {
            binding.remove();
            lastLocal = lastRemote = -1;
            return false;
        }, () -> { address = ""; completed = 0; });
    }

    /** 锁定时立即撤销调度，已入队任务仍执行清理分支，避免遗留口令副本。 */
    @Override public void close() {
        revoked = true;
        source.onChange(null);
        main.removeCallbacks(tick);
        if (pending != null) cancel(pending);
        io.shutdown();
    }
}
