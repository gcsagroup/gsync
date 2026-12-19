package org.gcsa.pbsync.android;

import org.junit.Test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;

/** 首页和账号共用的字符集合与长度边界跟随 Windows，断言不输出随机密码。 */
public class PasswordGeneratorTest {
    /** 两个入口首次打开都生成 24 位，默认包含全部四类字符。 */
    @Test public void sharedDefaults() {
        assertEquals(24, PasswordGenerator.DEFAULT_LENGTH);
        assertEquals(15, PasswordGenerator.ALL_GROUPS);
    }

    @Test public void usesExactlyTheRequestedGroups() {
        String[] classes = {"[a-z]", "[A-Z]", "[0-9]", "[!@#$%&*+_=?.:\\-]"};
        for (int mask = 1; mask <= 15; mask++) {
            for (int length : new int[]{8, 24, 64}) {
                String result = PasswordGenerator.generate(length, mask);
                assertEquals(length, result.length());
                int present = 0;
                for (int i = 0; i < classes.length; i++) {
                    if (result.matches(".*" + classes[i] + ".*")) present |= 1 << i;
                }
                assertEquals(mask, present);
            }
        }
    }

    /** 长度和选项越界时应直接拒绝，不能陷入空字符集重试。 */
    @Test public void rejectsInvalidSettings() {
        for (int mask : new int[]{0, -1, 16, 31})
            assertThrows(IllegalArgumentException.class, () -> PasswordGenerator.generate(24, mask));
        for (int size : new int[]{7, 65})
            assertThrows(IllegalArgumentException.class, () -> PasswordGenerator.generate(size, 15));
    }
}
