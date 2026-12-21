package org.gcsa.pbsync.android;

// 文件选择器切到后台时主界面照常锁定。仅保留操作、URI 与条目标识；重新解锁同一库后才访问内容。
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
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
    private final MainActivity app;
    private final VaultLocations locations;
    private Pending pending;
    private Uri selected;
    VaultFileActions(MainActivity app,VaultLocations locations) { this.app=app; this.locations=locations; }
    void attachments(SpaceSession session,String item,boolean books) {
        app.work(()->{
            var row=session.storage().revision(books,item);
            var parts=row.getJSONObject("item").getJSONArray("attachments");
            ArrayList<String> labels=new ArrayList<>(); ArrayList<Pending> choices=new ArrayList<>();
            String identity=session.storage().identity(), version=row.getString("id");
            choices.add(new Pending(Mode.ADD,identity,books,item,"",version)); labels.add("添加附件");
            for(int i=0;i<parts.length();i++) {
                JSONObject part=parts.getJSONObject(i);
                for(Mode mode:List.of(Mode.REPLACE,Mode.EXPORT)) {
                    labels.add((mode==Mode.EXPORT?"导出 · ":"替换 · ")+part.getString("name"));
                    choices.add(new Pending(mode,identity,books,item,part.getString("id"),version));
                }
            }
            return new Options(labels,choices);
        },options->app.protect(new AlertDialog.Builder(app).setTitle("附件").setItems(options.labels.toArray(new String[0]),
            (d,w)->pick(options.choices.get(w))).setNegativeButton("取消",null).create()),false);
    }
    private record Options(List<String> labels,List<Pending> choices) {}
    void backup(SpaceSession session,boolean backup) {
        try { pick(new Pending(backup?Mode.BACKUP:Mode.RESTORE,session.storage().identity(),false,"","","")); }
        catch(Exception error) { app.setStatus("保险库已锁定。"); }
    }
    private void pick(Pending operation) {
        pending=operation; selected=null;
        Intent intent;
        if(operation.mode==Mode.BACKUP || operation.mode==Mode.RESTORE) {
            intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            if (operation.mode == Mode.RESTORE) intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION |
                Intent.FLAG_GRANT_WRITE_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        }
        else {
            intent=new Intent(operation.mode==Mode.EXPORT?Intent.ACTION_CREATE_DOCUMENT:Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE).setType("application/octet-stream");
            if(operation.mode==Mode.EXPORT) intent.putExtra(Intent.EXTRA_TITLE,"附件-"+operation.attachment);
            else intent.setType("*/*");
        }
        app.startActivityForResult(intent,PICK);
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
                    if(!session.draft(op.item).version().equals(op.version)) throw new VaultException("内容已更改，请重新选择附件。");
                    if(op.mode==Mode.EXPORT) {
                        byte[] data=session.attachment(op.item,op.attachment);
                        try(OutputStream out=app.getContentResolver().openOutputStream(uri,"wt")) {
                            if(out==null) throw new VaultException("无法保存到这里，请换一个位置。");
                            out.write(data);
                        } finally { Arrays.fill(data,(byte)0); }
                    } else {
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
