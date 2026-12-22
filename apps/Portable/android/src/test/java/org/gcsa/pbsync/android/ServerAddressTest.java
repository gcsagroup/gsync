package org.gcsa.pbsync.android;

import org.gcsa.pbsync.DavStorage;
import org.gcsa.pbsync.VaultException;
import org.junit.Test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;

/** 只解析地址，不连接网络。HTTP 范围与 Windows 私网监听一致，HTTPS 仍保留完整协议和路径。 */
public class ServerAddressTest {
    private static String normalized(String address) throws Exception {
        return new DavStorage(address, "fixture", new char[0]).address();
    }

    @Test public void acceptsExplicitPrivateHttpAndPreservesHttps() throws Exception {
        for (String host : new String[]{"10.0.0.1", "172.16.0.1", "172.31.255.254", "192.168.0.1", "127.0.0.1"}) {
            String url = "http://" + host + ":49178/dav/test";
            assertEquals(url + "/", normalized(url));
        }
        assertEquals("https://example.test/dav/", normalized("https://example.test/dav"));
        assertEquals("https://192.168.1.10/", normalized("https://192.168.1.10/"));
    }

    /** 拒绝临界网段、畸形数字地址、带凭据或查询参数的 URL，避免把口令发往错误的接收方。 */
    @Test public void rejectsAmbiguousOrPublicCleartextTargets() {
        for (String host : new String[]{"172.15.1.1", "172.32.0.1", "192.169.0.1", "10.0.0.256",
                "10.00.0.1", "10.1", "10.1.1.1.example.test", "example.test", "169.254.1.1", "8.8.8.8"}) {
            assertThrows(VaultException.class, () -> normalized("http://" + host + "/dav/"));
        }
        for (String value : new String[]{"http:10.0.0.1", "http://user:secret@10.0.0.1/",
                "http://192.168.1.1/?key=x", "https://example.test/#path", "file:///tmp/test"}) {
            assertThrows(VaultException.class, () -> normalized(value));
        }
    }
}
