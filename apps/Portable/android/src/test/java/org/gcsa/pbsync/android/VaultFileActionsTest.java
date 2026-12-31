package org.gcsa.pbsync.android;

import org.junit.Test;
import static org.junit.Assert.*;

/** 选择器返回时可能已重新解锁，模拟同身份的副本与原位置被替换两种情况。 */
public class VaultFileActionsTest {
    @Test public void requiresOriginalVaultAtOriginalLocation() {
        String location = "content://test/tree/1?pbsyncLocalName=a.gsync";
        var scope = new VaultFileActions.Scope("original", location);
        assertTrue(scope.matches("original", location));
        assertFalse(scope.matches("other", location));
        assertFalse(scope.matches("original", "content://test/tree/1?pbsyncLocalName=b.gsync"));
        assertFalse(scope.matches("original", "https://example.invalid/dav/"));
    }

    @Test public void missingLocationOrIdentityCannotAuthorizeResume() {
        assertFalse(new VaultFileActions.Scope("", "folder").matches("", "folder"));
        assertFalse(new VaultFileActions.Scope("vault", "").matches("vault", ""));
        assertFalse(new VaultFileActions.Scope("vault", null).matches("vault", null));
    }
}
