package org.gcsa.pbsync;

import com.sun.net.httpserver.HttpServer;
import java.net.InetSocketAddress;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.util.*;
import java.util.concurrent.atomic.AtomicInteger;
import javax.crypto.Cipher;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;
import org.json.JSONObject;
import org.junit.Test;
import static org.junit.Assert.*;

/** 使用临时回环服务和合成清单，验证本轮快照不会因回读回执而提前吸收下一轮的变化。 */
public class RemoteGenerationTest {
    private final String identity = UUID.randomUUID().toString();
    private final byte[] key = new byte[32];

    // 只生成当前测试实例的合法清单，使失败定位到代次校验而非认证失败。
    private byte[] manifest(Object generation) throws Exception {
        byte[] nonce = new byte[12];
        new SecureRandom().nextBytes(nonce);
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(key, "AES"), new GCMParameterSpec(128, nonce));
        cipher.updateAAD(("PBsync|3|" + identity + "|1|manifest").getBytes(StandardCharsets.UTF_8));
        byte[] payload = VaultWire.encode(new JSONObject().put("generation", generation)
            .put("lookup", new JSONObject()).put("pages", new JSONObject()));
        byte[] body = cipher.doFinal(payload);
        byte[] sealed = Arrays.copyOf(nonce, nonce.length + body.length);
        System.arraycopy(body, 0, sealed, nonce.length, body.length);
        return VaultWire.encode(new JSONObject().put("format", 3).put("epoch", 1).put("id", identity)
            .put("salt", new byte[32]).put("sealed", sealed));
    }

    @Test public void keepsLastVerifiedGenerationWithoutExtraRequests() throws Exception {
        new SecureRandom().nextBytes(key);
        var packets = List.of(manifest(4), manifest(5), manifest(3), manifest("6"), manifest(6));
        AtomicInteger requests = new AtomicInteger();
        var server = HttpServer.create(new InetSocketAddress("127.0.0.1", 0), 0);
        server.createContext("/", request -> {
            try (request) {
                byte[] bytes = packets.get(requests.getAndIncrement());
                request.sendResponseHeaders(200, bytes.length);
                request.getResponseBody().write(bytes);
            }
        });
        server.start();
        try {
            var dav = new DavStorage("http://127.0.0.1:" + server.getAddress().getPort(), "fixture", new char[0]);
            RemoteVault remote = new RemoteVault(dav, null, key);
            try (remote) {
                assertEquals(4, remote.snapshotGeneration());
                assertEquals(1, requests.get());
                assertEquals(5, remote.generation());
                assertEquals(5, remote.snapshotGeneration());
                assertEquals(2, requests.get());
                assertThrows(VaultException.class, remote::generation);
                assertThrows(VaultException.class, remote::generation);
                assertEquals(5, remote.snapshotGeneration());
                assertEquals(6, remote.generation());
            }
            assertThrows(VaultException.class, remote::snapshotGeneration);
        } finally { server.stop(0); }
    }
}
