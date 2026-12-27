package org.gcsa.pbsync.android;

import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.Attachment;

/** 新增账号的附件只属于表单。移除只放弃引用，不能删除原文件或触发库内写入。 */
final class DraftAttachments extends LinearLayout {
    private final MainActivity app;
    private final LibraryUi ui;
    private final Runnable pick;
    private final TextView title;
    private final List<NewAccountDraft.File> files = new ArrayList<>();
    private AttachmentGrid grid;

    DraftAttachments(MainActivity app, LibraryUi ui, Runnable pick) {
        super(app);
        this.app = app;
        this.ui = ui;
        this.pick = pick;
        setOrientation(VERTICAL);
        title = AttachmentSection.inlineHeading(ui);
        addView(title);
        display();
    }

    boolean isEmpty() { return files.isEmpty(); }

    /** 选择器和后台提交分别使用快照，不从工作线程访问可变视图状态。 */
    List<NewAccountDraft.File> snapshot() { return new ArrayList<>(files); }

    void restore(List<NewAccountDraft.File> selected) {
        files.clear();
        files.addAll(selected);
        display();
    }

    List<SpaceSession.NewAttachment> submission() {
        var result = new ArrayList<SpaceSession.NewAttachment>();
        for (var file : files) {
            result.add(new SpaceSession.NewAttachment(file.card().name(), file.source(app.getContentResolver())));
        }
        return result;
    }

    private void display() {
        if (grid != null) removeView(grid);
        title.setText(files.isEmpty() ? "附件" : "附件  ·  " + files.size());
        var cards = new ArrayList<Attachment>();
        var sources = new java.util.HashMap<String, SpaceSession.AttachmentSource>();
        for (var file : files) {
            cards.add(file.card());
            sources.put(file.card().id(), file.source(app.getContentResolver()));
        }
        grid = new AttachmentGrid(app, ui, cards, file -> sources.get(file.id()), AttachmentGrid.Mode.DRAFT,
            () -> { if (isEnabled()) pick.run(); }, (action, file) -> {
                if (!isEnabled()) return;
                if (action == AttachmentGrid.Action.DELETE) {
                    files.removeIf(candidate -> candidate.card().id().equals(file.id()));
                    display();
                } else if (action == AttachmentGrid.Action.PREVIEW) {
                    app.previewAttachment(file, sources.get(file.id()), null);
                }
            });
        addView(grid, -1, -2);
    }
}
