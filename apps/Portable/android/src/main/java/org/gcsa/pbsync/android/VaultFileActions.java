package org.gcsa.pbsync.android;

// 文件选择器切到后台时主界面照常锁定。仅保留操作、URI 与条目标识；重新解锁同一库后才访问内容。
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
import org.json.JSONObject;
import java.io.*;
import java.util.*;

final class VaultFileActions {
    private static final int PICK=38;
    private enum Mode { ADD, REPLACE, EXPORT, BACKUP, RESTORE }
    private record Pending(Mode mode,String vault,boolean books,String item,String attachment,String version) {}
    // 跨系统选择器只保留定位所需的标识，附件列表及名称由当前窗口持有。
    private record AttachmentList(String vault, boolean books, String item, String version, List<AttachmentMenu.File> files) {
        Pending operation(Mode mode, String attachment) {
            return new Pending(mode, vault, books, item, attachment, version);
        }
    }
    private final MainActivity app;
    private final VaultLocations locations;
    private final LibraryUi ui;
    private Pending pending;
    private Uri selected;
    VaultFileActions(MainActivity app, VaultLocations locations, LibraryUi ui) {
        this.app = app;
        this.locations = locations;
        this.ui = ui;
    }

    /** 菜单显示名和附件 ID 取自同一条修订，避免同名附件导出时选错内容。 */
    void attachments(SpaceSession session, String item, boolean books) {
        app.work(() -> {
            var row = session.storage().revision(books, item);
            var parts = row.getJSONObject("item").getJSONArray("attachments");
            List<AttachmentMenu.File> files = new ArrayList<>();
            for (int i = 0; i < parts.length(); i++) {
                JSONObject part = parts.getJSONObject(i);
                files.add(new AttachmentMenu.File(part.getString("id"), part.getString("name"), part.optLong("remoteSize")));
            }
            return new AttachmentList(session.storage().identity(), books, item, row.getString("id"), files);
        }, list -> AttachmentMenu.show(app, ui, list.files,
            () -> selectSource(list.operation(Mode.ADD, "")),
            (action, file) -> {
                switch (action) {
                    case PREVIEW -> preview(session, books, item, list.version, file);
                    case EXPORT -> pick(list.operation(Mode.EXPORT, file.id()), exportIntent(file.name()));
                    case REPLACE -> selectSource(list.operation(Mode.REPLACE, file.id()));
                    case DELETE -> removeAttachment(session, list, file);
                }
            }), false);
    }

    private void selectSource(Pending action) {
        pick(action, new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"));
    }

    // 删除只走当前解锁会话，提交成功后重新读取清单，让下次操作使用新的条目版本。
    private void removeAttachment(SpaceSession session, AttachmentList list, AttachmentMenu.File file) {
        app.work(() -> {
            if (session.bookmarks() != list.books) throw new VaultException("请重新选择附件。");
            session.removeAttachment(list.item, file.id(), list.version);
            return null;
        }, ignored -> {
            app.setStatus("附件已删除");
            attachments(session, list.item, list.books);
        }, true);
    }

    // 使用本次解锁的串行队列读取并校验内容，预览不进入跨选择器的 Pending 状态。
    private void preview(SpaceSession session, boolean books, String item, String version, AttachmentMenu.File file) {
        app.work(() -> session.attachment(books, item, file.id(), version), data -> {
            app.setStatus("");
            new AttachmentPreview(app, ui, file.name()).show(data);
        }, true);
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
            pick(new Pending(backup ? Mode.BACKUP : Mode.RESTORE, session.storage().identity(), false, "", "", ""), intent);
        } catch (Exception error) {
            app.setStatus("保险库已锁定。");
        }
    }

    private void pick(Pending operation, Intent intent) {
        pending = operation;
        selected = null;
        app.startActivityForResult(intent, PICK);
    }
    boolean result(int request,int result,Intent data,SpaceSession session) {
        if(request!=PICK) return false;
        if(result!=Activity.RESULT_OK || data==null || data.getData()==null) { pending=null; selected=null; return true; }
        selected=data.getData();
        // 只有恢复后要继续打开的新库需要跨启动持久授权，备份只借用本次授权。
        if (pending != null && pending.mode == Mode.RESTORE) {
            int grants = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
            try { app.getContentResolver().takePersistableUriPermission(selected, data.getFlags() & grants); }
            catch (SecurityException denied) {
                selected = null; pending = null;
                app.setStatus("无法保留访问权限，请换一个文件夹。");
                return true;
            }
        }
        if(session==null) app.setStatus("请重新解锁原保险库以继续文件操作。");
        else resume(session);
        return true;
    }
    boolean resume(SpaceSession session) {
        if(pending==null || selected==null) return false;
        Pending op=pending; Uri uri=selected; selected=null; pending=null;
        try {
            if(!op.vault.equals(session.storage().identity())) { app.setStatus("请切换回刚才的保险库再试。"); return false; }
            if(op.mode==Mode.BACKUP || op.mode==Mode.RESTORE) { app.show(); backupForm(session,uri,op.mode==Mode.BACKUP); }
            else app.mutate(()->{
                session.select(op.books);
                try {
                    if(op.mode==Mode.EXPORT) {
                        byte[] data=session.attachment(op.books,op.item,op.attachment,op.version);
                        try(OutputStream out=app.getContentResolver().openOutputStream(uri,"wt")) {
                            if(out==null) throw new VaultException("无法保存到这里，请换一个位置。");
                            out.write(data);
                        } finally { Arrays.fill(data,(byte)0); }
                    } else {
                        if(!session.draft(op.item).version().equals(op.version)) throw new VaultException("内容已更改，请重新选择附件。");
                        String name="附件";
                        try(Cursor meta=app.getContentResolver().query(uri,new String[]{OpenableColumns.DISPLAY_NAME},null,null,null)) {
                            if(meta!=null && meta.moveToFirst() && meta.getString(0)!=null) name=meta.getString(0);
                        }
                        try(InputStream in=app.getContentResolver().openInputStream(uri)) {
                            if(in==null) throw new VaultException("无法读取选择的附件。");
                            byte[] bytes=SpaceSession.readLimited(in,AttachmentBlocks.MAX);
                            try { session.attach(op.item,op.mode==Mode.ADD?null:op.attachment,name,bytes); }
                            finally { Arrays.fill(bytes,(byte)0); }
                        }
                    }
                } finally { session.select(app.currentBooks()); }
            });
            return true;
        } catch(Exception error) { app.setStatus("保险库已锁定。"); return false; }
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
