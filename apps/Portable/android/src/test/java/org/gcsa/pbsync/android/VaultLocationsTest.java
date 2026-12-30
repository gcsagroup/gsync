package org.gcsa.pbsync.android;

import org.gcsa.pbsync.VaultException;
import org.junit.Test;
import static org.junit.Assert.*;

/** 仅核对文件名规则，不申请 Android 目录权限。已保存的授权不能被自动改名后复用。 */
public class VaultLocationsTest {
    @Test public void distinguishesDraftFromStoredName() throws Exception {
        assertEquals("工作😀.gsync", VaultLocations.filename(" 工作😀 "));
        assertTrue(VaultLocations.isStoredFilename("工作😀.GSync"));
        for (String invalid : new String[]{" 工作.gsync", "a.gsync ", "a", ".gsync", "a.gſync", "../a.gsync"})
            assertFalse(VaultLocations.isStoredFilename(invalid));
    }

    @Test public void preservesUtf8IdentityAndByteLimit() throws Exception {
        String exact = "界".repeat(83);
        assertEquals(exact + ".gsync", VaultLocations.filename(exact));
        for (String invalid : new String[]{exact + "a", "\0a", "a\n", "a\rb", "a\ud800", "b\udc00", "a\\b"})
            assertThrows(VaultException.class, () -> VaultLocations.filename(invalid));
    }
}
