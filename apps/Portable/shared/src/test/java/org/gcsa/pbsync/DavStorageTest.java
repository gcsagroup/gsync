package org.gcsa.pbsync;

import com.sun.net.httpserver.HttpServer;
import java.io.ByteArrayInputStream;
import java.net.InetSocketAddress;
import java.util.concurrent.atomic.AtomicBoolean;
import org.junit.Test;
import static org.junit.Assert.*;

/** 合成字节流和本机临时端口验证响应边界，不使用真实服务器或凭据。 */
public class DavStorageTest {
    @Test public void readsOnlyOneBytePastLimitAndRejectsStalledStreams() throws Exception {
        var source = new ByteArrayInputStream(new byte[500]);
        assertThrows(VaultException.class, () -> SpaceSession.readLimited(source, 36));
        assertEquals(463, source.available());
        assertThrows(VaultException.class, () -> SpaceSession.readLimited(source, 0));
        assertEquals(462, source.available());
        var shortReads = new ByteArrayInputStream(new byte[8]) {
            @Override public int read(byte[] dest, int offset, int size) {
                return super.read(dest, offset, Math.min(1, size));
            }
        };
        assertEquals(8, SpaceSession.readLimited(shortReads, 8).length);
        var stalled = new ByteArrayInputStream(new byte[1]) {
            @Override public int read(byte[] dest, int offset, int size) { return 0; }
        };
        assertThrows(VaultException.class, () -> SpaceSession.readLimited(stalled, 1));
    }

    /** 锁定可能发生在收到响应头之后，旧目录结果和对象正文均不得交给新会话。 */
    @Test public void discardsRevokedResponses() throws Exception {
        AtomicBoolean locked = new AtomicBoolean();
        var server = HttpServer.create(new InetSocketAddress("127.0.0.1", 0), 0);
        server.createContext("/", request -> {
            try (request) {
                request.sendResponseHeaders(request.getRequestMethod().equals("PROPFIND") ? 207 : 200, 1);
                locked.set(true);
                request.getResponseBody().write(1);
            }
        });
        server.start();
        try {
            var dav = new DavStorage("http://127.0.0.1:" + server.getAddress().getPort(), "fixture", new char[0], locked::get);
            assertThrows(VaultException.class, dav::directoryListing);
            locked.set(false);
            assertThrows(VaultException.class, () -> dav.objectRequest("manifest.pbv", null, null));
        } finally { server.stop(0); }
    }
}
