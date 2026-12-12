package org.gcsa.pbsync.android;

import android.app.Activity;
import org.gcsa.pbsync.BookmarkAIStore;
import org.gcsa.pbsync.DavStorage;
import java.io.IOException;
import java.util.Set;

/** 网页工具需要访问当前收藏会话；应用切到后台或换库后丢弃之前的结果。 */
abstract class BookmarkActivity extends Activity {
    final DavStorage webdav(String url, String username, char[] password) throws IOException {
        boolean debug = (getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        if (!debug && !"https".equalsIgnoreCase(android.net.Uri.parse(url.trim()).getScheme()))
            throw new IOException("请输入 HTTPS WebDAV 目录。");
        return new DavStorage(url, username, password);
    }

    abstract void analyzeBookmarks(Set<String> selected, String scope);
    abstract boolean activeSpace(BookmarkAIStore opened);
    abstract void openAIItem(String uid);
    abstract void aiSaved();
}
