package org.gcsa.pbsync;

import org.junit.Test;
import static org.junit.Assert.*;

/** 同一来源在本地和远端均须按规范协议、主机和有效端口精确匹配。 */
public class CredentialOriginTest {
    @Test public void normalizesStoredAddressesOnly() {
        String site = "https://example.invalid";
        assertEquals(site, CredentialOrigin.of("HTTPS://Example.invalid:443/login?lang=zh"));
        assertTrue(CredentialOrigin.isCanonical(site));
        assertTrue(CredentialOrigin.isCanonical(site + ":65535"));
        assertTrue(CredentialOrigin.isCanonical("https://[::1]:8443"));
        for (String suffix : new String[] {":443", "/login", "?q=1", "#section"})
            assertFalse(CredentialOrigin.isCanonical(site + suffix));
    }

    @Test public void excludesInvalidAndUnscopedAddresses() {
        for (String value : new String[] {null, "", "bad url", "http://example.invalid",
            "https://name@example.invalid", "https://example.invalid:0", "https://example.invalid:65536",
            "https://example.invalid:", "https://example.invalid:bad"}) {
            assertEquals("", CredentialOrigin.of(value));
            assertFalse(CredentialOrigin.isCanonical(value));
        }
    }
}
