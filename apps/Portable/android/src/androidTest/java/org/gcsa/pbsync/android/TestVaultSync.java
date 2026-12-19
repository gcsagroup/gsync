package org.gcsa.pbsync.android;

import android.content.Context;
import android.net.Uri;
import android.provider.DocumentsContract;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.UUID;
import org.gcsa.pbsync.*;
import static org.gcsa.pbsync.android.VaultInteropTest.check;

/** 仅在专用模拟器使用已授权测试目录和临时回环服务。所有文件与账号均为合成样本。 */
final class TestVaultSync {
    private static final String SECRET = "fixture-master";

    /** 校验分区存储下的创建、拒绝重名、修改回写、重开及恢复。只清理本次生成的随机文件。 */
    static void documents(Context context, Path run) throws Exception {
        Uri tree = DocumentsContract.buildTreeDocumentUri("com.android.externalstorage.documents", "primary:Documents/GsyncTest");
        VaultLocations locations = new VaultLocations(context);
        String name = "test-" + UUID.randomUUID();
        String source = locations.newLocation(tree, name);
        String copy = locations.newLocation(tree, name + "-copy");
        try {
            try (var session = new SpaceSession(locations.open(source, SECRET.toCharArray(), null, true), run, false)) {
                session.save(null, "login", "test", "https://example.test", "demo", "test", "", null);
                try (var duplicate = locations.open(source, SECRET.toCharArray(), null, true)) {
                    throw new AssertionError("覆盖了同名文件");
                } catch (VaultException expected) { check(expected.getMessage().contains("同名"), "未识别同名文件"); }
            }
            try (var vault = locations.open(source, SECRET.toCharArray(), null, false)) {
                check(vault.entries(false, false).size() == 1, "重开后丢失修改");
                locations.backup(vault, copy, SECRET.toCharArray(), false);
            }
            try (var vault = locations.open(copy, SECRET.toCharArray(), null, false)) {
                check(vault.entries(false, false).size() == 1, "恢复文件缺少账号");
            }
        } finally {
            for (String suffix : new String[]{".gsync", "-copy.gsync"}) {
                Uri uri = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree) + "/" + name + suffix);
                try { DocumentsContract.deleteDocument(context.getContentResolver(), uri); }
                catch (java.io.FileNotFoundException absent) { /* 创建失败时可能没有产物。 */ }
            }
        }
    }

    /** 两端从同一条目分叉，分别编辑和加附件，检查合并、重试、回收站与本机授权隔离。 */
    static void exchange(Context context, Path run, String address) throws Exception {
        check(address.startsWith("http://127.0.0.1:"), "仅允许测试回环服务");
        DavStorage dav = new DavStorage(address, "fixture", "fixture-only".toCharArray());
        SqlVault local = SqlVault.create(context, run.resolve("sync.gsync"), SECRET.toCharArray());
        try (var source = new SpaceSession(local, run, false)) {
            source.save(null, "login", "original", "https://moved.example.test:8443/", "demo", "initial", "", null);
            String id = source.entries(false).get(0).id();
            check(!SyncTarget.inspect(dav, local.identity()), "空目录探测失败");
            RemoteVault.restore(dav, SECRET.toCharArray(), local);
            check(SyncTarget.inspect(dav, local.identity()), "未识别已有库");
            try {
                SyncTarget.inspect(dav, UUID.randomUUID().toString());
                throw new AssertionError("允许连接不同库");
            } catch (VaultException expected) { check(expected.getMessage().contains("其他保险库"), "身份拒绝原因不符"); }
            RemoteVault peer = new RemoteVault(dav, SECRET.toCharArray());
            try (var remote = new SpaceSession(peer, run, false)) {
                source.save(id, "login", "local", "", "demo", "local", "", null);
                remote.save(id, "login", "remote", "", "demo", "remote", "", null);
                byte[] data = new byte[262160];
                data[4] = 7;
                remote.attach(id, null, "remote.bin", data);
                source.save(null, "login", "Android remote", "https://moved.example.test:8443/", "android", "device-test", "", null);
                String added = source.entries(false).stream().filter(e -> !e.id().equals(id)).findFirst().get().id();
                source.attach(added, null, "Android.bin", data);
                source.select(true);
                source.save(null, "bookmark", "local book", "https://example.test", "", "", "", null);
                source.select(false);
                VaultExchange.synchronize(local, peer, peer.generation());
                check(local.itemHistory(id).size() == 4, "并发历史丢失");
                check(remote.detail(id).password().equals(source.detail(id).password()), "获胜版本不同");
                check(Arrays.equals(data, source.attachment(id, source.attachments(id).getJSONObject(0).getString("id"))), "下载附件损坏");
                check(Arrays.equals(data, remote.attachment(added, remote.attachments(added).getJSONObject(0).getString("id"))), "上传附件损坏");
                long generation = peer.generation();
                check(!VaultExchange.synchronize(local, peer, generation) && generation == peer.generation(), "重试重复写入");
                // 请求被撤销时不能丢弃尚未上传的编辑；恢复后重新比较修订，不能重复写入。
                source.save(null, "login", "offline", "", "", "", "", null);
                try {
                    new DavStorage(address, "fixture", "fixture-only".toCharArray(), () -> true)
                        .objectRequest("manifest.pbv", null, null);
                    throw new AssertionError("已撤销的通道仍在发送请求");
                } catch (VaultException expected) { check(expected.getMessage().contains("锁定"), "撤销原因错误"); }
                VaultExchange.synchronize(local, peer, peer.generation());
                String offline = remote.entries(false).stream().filter(row -> row.title().equals("offline")).findFirst().get().id();
                remote.delete(offline);
                remote.delete(id);
                VaultExchange.synchronize(local, peer, peer.generation());
                check(source.entries(true).size() == 2, "删除未向本机传播");
                SyncBinding binding = new SyncBinding(context, local);
                byte[] key = peer.deviceKey();
                try {
                    binding.save(address, "fixture", "fixture-only".toCharArray(), key, peer.generation());
                    check(Arrays.equals(key, (byte[])binding.read().get("key")), "本机授权重读失败");
                } finally { binding.remove(); Arrays.fill(key, (byte)0); }
                check(!binding.exists() && source.entries(false).size() == 1 && remote.entries(false).size() == 1,
                    "断开误删库或未移除授权");
            }
        }
    }
}
