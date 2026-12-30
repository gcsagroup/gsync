package org.gcsa.pbsync.android;

import java.nio.charset.StandardCharsets;
import org.junit.Test;
import static org.junit.Assert.assertThrows;

/** 使用本地 XML 模拟首次绑定。只有目标目录自身的成功类型属性能证明空目录。 */
public class SyncTargetTest {
    private static final String HOME = "https://example.org/dav/";
    private static final String SELF = "<href>/dav/</href>";
    private static final String TYPE = "<prop><resourcetype><collection/></resourcetype></prop>";
    private static final String OK = "<status>HTTP/1.1 200 OK</status>";
    private static final String GROUP = "<propstat>" + TYPE + OK + "</propstat>";

    private static void inspect(String body) throws Exception {
        String xml = "<multistatus xmlns='DAV:'><response>" + body + "</response></multistatus>";
        SyncTarget.requireEmpty(HOME, xml.getBytes(StandardCharsets.UTF_8));
    }

    @Test public void acceptsOnlyTheSelectedEmptyCollection() throws Exception {
        inspect(SELF + GROUP);
        inspect("<href>" + HOME + "</href><propstat>" + OK + TYPE + "</propstat>");
        for (String bad : new String[]{"", SELF + SELF, "<href>https://other.example.org/dav/</href>",
                "<wrapper>" + SELF + "</wrapper>", SELF + "</response><response>" + SELF})
            assertThrows(Exception.class, () -> inspect(bad + GROUP));
    }

    @Test public void neverCombinesDifferentPropertiesOrAcceptsTruncation() {
        String failed = "<status>HTTP/1.1 404 ignored 200 OK</status>";
        for (String invalid : new String[]{"<propstat>" + TYPE + failed + "</propstat>",
                "<propstat>" + TYPE + failed + "</propstat><propstat><prop/>" + OK + "</propstat>",
                "<propstat><collection/>" + OK + "</propstat>", "<propstat>" + TYPE + OK + OK + "</propstat>",
                GROUP + "<incomplete>", GROUP.replace("collection/", "collection xmlns='other'/")})
            assertThrows(Exception.class, () -> inspect(SELF + invalid));
        assertThrows(Exception.class, () -> SyncTarget.requireEmpty(HOME,
            ("<!DOCTYPE multistatus><multistatus xmlns='DAV:'><response>" + SELF + GROUP
                + "</response></multistatus>").getBytes(StandardCharsets.UTF_8)));
    }
}
