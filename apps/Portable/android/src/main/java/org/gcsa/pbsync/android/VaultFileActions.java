package org.gcsa.pbsync.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.webkit.MimeTypeMap;
import android.widget.*;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.AttachmentBlocks;
import org.gcsa.pbsync.VaultException;
import org.gcsa.pbsync.SpaceSession.Attachment;
import org.gcsa.pbsync.SpaceSession.AttachmentList;
import java.io.*;
import java.util.*;

/** 调用系统文件选择器。添加和下载附件可在原页面完成，跨锁定仅保留操作标识与临时 URI。 */
final class VaultFileActions {
    private static final int PICK=38;
    private enum Mode {
        ADD(AttachmentPicker.SAVED_ITEM), EXPORT(AttachmentPicker.DOWNLOAD), BACKUP(PICK), RESTORE(PICK);

        final int request;
        Mode(int request) { this.request = request; }
    }
    // 选择文件会离开应用，跨锁定只保留校验身份和版本所需的标识，不保留文件名、缩略图或正文。
    // 复制库或从备份恢复时可以保留原身份。只有位置和身份同时匹配，才能继续上次选择器的操作。
    record Scope(String vault, String location) {
        boolean matches(String currentVault, String currentLocation) {
            return vault != null && !vault.isEmpty() && vault.equals(currentVault)
                && location != null && !location.isEmpty() && location.equals(currentLocation);
        }
    }
    private record Pending(Mode mode, Scope scope, boolean books, String item, String attachment, String version) {}
    private final MainActivity app;
    private final VaultLocations locations;
    private Pending pending;
    private Uri selected;

    VaultFileActions(MainActivity app, VaultLocations locations) {
        this.app = app;
        this.locations = locations;
    }

    /** 添加始终分配新 ID，同名文件也不会覆盖已有附件。 */
    boolean addAttachment(AttachmentList list, AttachmentSection target) {
        if (!app.startAttachmentPicker(target, null)) return false;
        pending = new Pending(Mode.ADD, new Scope(list.vault(), locations.recent()), list.books(), list.item(), "", list.version());
        selected = null;
        return true;
    }

    /** 交给系统保存框的名称与下载目标来自同一条修订。 */
    void downloadAttachment(AttachmentList list, Attachment file, AttachmentSection target) {
        if (!app.startAttachmentPicker(target, exportIntent(file.name()))) {
            Toast.makeText(app, "暂时无法打开保存位置，请稍后重试。", Toast.LENGTH_SHORT).show();
            return;
        }
        pending = new Pending(Mode.EXPORT, new Scope(list.vault(), locations.recent()), list.books(), list.item(), file.id(), list.version());
        selected = null;
    }

    /** 跨端附件名可能带路径，保存框只接收末段。实际写入位置始终由用户选择的 URI 决定。 */
    static Intent exportIntent(String storedName) {
        int separator = Math.max(storedName.lastIndexOf('/'), storedName.lastIndexOf('\\'));
        String name = storedName.substring(separator + 1).replaceAll("\\p{Cc}", "_");
        if (name.trim().isEmpty() || name.equals(".") || name.equals("..")) name = "附件";

        // 仅用末尾扩展名匹配文档类型，避免选择器补错后缀。未知类型或无后缀时不改写文件名。
        int dot = name.lastIndexOf('.');
        String mime = dot > 0 && dot < name.length() - 1
            ? MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substring(dot + 1).toLowerCase(Locale.ROOT))
            : null;
        return new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
            .setType(mime == null ? "application/octet-stream" : mime)
            .putExtra(Intent.EXTRA_TITLE, name);
    }

    /** 只有恢复需要在重启后继续访问新库，备份仍只借用本次目录授权。 */
    void backup(SpaceSession session, boolean backup) {
        try {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            if (!backup) intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION |
                Intent.FLAG_GRANT_WRITE_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            Scope scope = new Scope(session.storage().identity(), locations.recent());
            pending = new Pending(backup ? Mode.BACKUP : Mode.RESTORE, scope, false, "", "", "");
            selected = null;
            app.startActivityForResult(intent, PICK);
        } catch (Exception error) {
            pending = null;
            app.setStatus("保险库已锁定。");
        }
    }

    /** 只接受对应操作的返回值。取消时保留原页面，不能继续使用上次授权的位置。 */
    boolean result(int request, int result, Intent data, SpaceSession session, AttachmentSection target) {
        if (pending == null || request != pending.mode.request) return false;
        if(result!=Activity.RESULT_OK || data==null || data.getData()==null) { pending=null; selected=null; return true; }
        selected=data.getData();
        // 只有恢复后要继续打开的新库需要跨启动持久授权，备份只借用本次授权。
        if (pending.mode == Mode.RESTORE) {
            int grants = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
            try { app.getContentResolver().takePersistableUriPermission(selected, data.getFlags() & grants); }
            catch (SecurityException denied) {
                selected = null; pending = null;
                app.setStatus("无法保留访问权限，请换一个文件夹。");
                return true;
            }
        }
        if(session==null) app.setStatus("请重新解锁原保险库以继续文件操作。");
        else resume(session, target);
        return true;
    }
    /** 期间发生锁定时，原页面已经销毁，只有重新解锁同一库才能继续。 */
    boolean resume(SpaceSession session) {
        return resume(session, null);
    }

    private boolean resume(SpaceSession session, AttachmentSection target) {
        if(pending==null || selected==null) return false;
        Pending op=pending; Uri uri=selected; selected=null; pending=null;
        try {
            if (!op.scope.matches(session.storage().identity(), locations.recent())) {
                app.setStatus("保险库或位置已改变，请在原保险库重新选择文件。");
                return false;
            }
            if (op.mode == Mode.EXPORT) {
                download(session, op, uri, target == null);
            } else if (op.mode == Mode.ADD && target != null) {
                target.add(() -> attach(session, op, uri));
            } else if (op.mode == Mode.ADD) {
                app.mutate(() -> {
                    session.select(op.books);
                    try { attach(session, op, uri); }
                    finally { session.select(app.currentBooks()); }
                });
            } else {
                app.show();
                backupForm(session, uri, op.mode == Mode.BACKUP);
            }
            return true;
        } catch(Exception error) { app.setStatus("保险库已锁定。"); return false; }
    }

    // 下载是只读操作。先核对原修订，再打开用户授权的目标，失败也不重建仍在使用的编辑或预览页面。
    private void download(SpaceSession session, Pending op, Uri uri, boolean afterUnlock) {
        boolean started = app.work(() -> {
            if (!"content".equals(uri.getScheme())) throw new VaultException("请重新选择保存位置。");
            byte[] data = session.attachment(op.books, op.item, op.attachment, op.version);
            try (OutputStream out = app.getContentResolver().openOutputStream(uri, "wt")) {
                if (out == null) throw new VaultException("无法保存到这里，请换一个位置。");
                out.write(data);
            } finally { Arrays.fill(data, (byte) 0); }
            return "附件已保存";
        }, message -> downloadFinished(message, afterUnlock), false,
            error -> downloadFinished(MainActivity.message(error), afterUnlock));
        if (!started) downloadFinished("正在处理其他操作，请稍后重试。", afterUnlock);
    }

    private void downloadFinished(String message, boolean afterUnlock) {
        if (afterUnlock) app.show();
        Toast.makeText(app, message, Toast.LENGTH_SHORT).show();
    }

    // 直接返回与重新解锁共用同一写入路径。只在原空间读取临时授权，随后按发起时的修订提交。
    private AttachmentList attach(SpaceSession session, Pending op, Uri uri) throws Exception {
        if (session.bookmarks() != op.books || !"content".equals(uri.getScheme()))
            throw new VaultException("请重新选择附件。");
        String name = "附件";
        try (Cursor meta = app.getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (meta != null && meta.moveToFirst() && !meta.isNull(0)) name = meta.getString(0);
        }
        try (InputStream in = app.getContentResolver().openInputStream(uri)) {
            if (in == null) throw new VaultException("无法读取选择的附件。");
            byte[] bytes = SpaceSession.readLimited(in, AttachmentBlocks.MAX);
            try { return session.attach(op.item, null, name, bytes, op.version); }
            finally { Arrays.fill(bytes, (byte) 0); }
        }
    }

    private void backupForm(SpaceSession session,Uri tree,boolean backup) {
        LinearLayout form=app.fields();
        EditText name=app.input("文件名",backup?"保险库备份.gsync":"恢复的保险库.gsync",false);
        String passwordLabel = backup ? "备份文件的主密码" : "新保险库的主密码";
        EditText pass=app.input(passwordLabel,"",true), repeat=app.input("确认主密码","",true);
        app.addField(form,name,"文件名"); app.addField(form,pass,passwordLabel); app.addField(form,repeat,"确认主密码");
        AlertDialog dialog=new AlertDialog.Builder(app).setTitle(backup?"完整备份":"恢复到新文件").setView(app.scroll(form))
            .setNegativeButton("取消",null).setPositiveButton("保存",null).create();
        app.protect(dialog);
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v->{
            if(pass.length()==0 || !android.text.TextUtils.equals(pass.getText(),repeat.getText())) { repeat.setError("两次输入的密码不一致"); return; }
            try {
                String target = locations.newLocation(tree, name.getText().toString());
                char[] password = app.take(pass);
                repeat.getText().clear();
                dialog.dismiss();
                if (!backup) {
                    app.restoreFile(session, target, password);
                    return;
                }
                if (!app.work(() -> locations.exists(target), exists -> {
                    if (!exists) { writeBackup(session, target, password, false); return; }
                    AlertDialog confirm = new AlertDialog.Builder(app).setMessage("替换现有备份？")
                        .setPositiveButton("替换", (d,w) -> writeBackup(session, target, password.clone(), true))
                        .setNegativeButton("取消", null).create();
                    app.protect(confirm, () -> Arrays.fill(password, (char)0));
                }, false, error -> {
                    Arrays.fill(password, (char)0);
                    app.setStatus(MainActivity.message(error));
                })) Arrays.fill(password, (char)0);
            } catch(Exception error) { name.setError(MainActivity.message(error)); }
        });
    }

    private void writeBackup(SpaceSession session, String target, char[] password, boolean replace) {
        if (!app.work(() -> {
            try { locations.backup(session.storage(), target, password, replace); return true; }
            finally { Arrays.fill(password, (char)0); }
        }, ignored -> app.setStatus("备份已保存"), true)) Arrays.fill(password, (char)0);
    }
}
