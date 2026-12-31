package org.gcsa.pbsync.android;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.Objects;
import org.gcsa.pbsync.SpaceSession.Entry;

/** 一次列表读取对应一份摘要。全库搜索索引由后台构造，目录页只在主线程按原顺序追加。 */
final class LibraryRows {
    private record Words(String title, String url, String username) {
        boolean contains(String query) {
            return title.contains(query) || url.contains(query) || username.contains(query);
        }
    }

    private final ArrayList<Entry> rows;
    private final List<Entry> view;
    private final Words[] index;

    LibraryRows(List<Entry> entries, boolean global) {
        rows = new ArrayList<>(entries);
        view = Collections.unmodifiableList(rows);
        index = global ? new Words[rows.size()] : null;
        // 仅索引列表原本展示的字段，不拼接跨字段文本，也不索引口令或备注。
        if (global) for (int i = 0; i < rows.size(); i++) {
            Entry row = rows.get(i);
            index[i] = new Words(row.title().toLowerCase(Locale.ROOT), row.url().toLowerCase(Locale.ROOT),
                row.username().toLowerCase(Locale.ROOT));
        }
    }

    boolean global() { return index != null; }
    List<Entry> entries() { return view; }

    // 调用方已核对目录及代次。禁止把分页结果追加到全库索引，否则行号将不再对应。
    void append(LibraryRows page) {
        if (global() || page.global()) throw new IllegalStateException("搜索结果不能续页");
        rows.addAll(page.rows);
    }

    /** 传入已去除首尾空白的查询。清空时目录页直接复用，回收站保留所有层级的已删除项。 */
    List<Entry> visible(String query, String folder, boolean trash) {
        if (query.isEmpty()) {
            if (trash || !global()) return view;
            List<Entry> local = new ArrayList<>();
            for (Entry row : rows) if (Objects.equals(folder, row.parent())) local.add(row);
            return local;
        }
        if (!global()) return List.of();
        String term = query.toLowerCase(Locale.ROOT);
        List<Entry> matches = new ArrayList<>();
        for (int i = 0; i < index.length; i++) if (index[i].contains(term)) matches.add(rows.get(i));
        return matches;
    }
}
