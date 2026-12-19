package org.gcsa.pbsync.android;

import java.security.SecureRandom;
import java.util.Arrays;

/** 本机随机生成密码。编辑器仅在明确填入时更改草稿，独立生成器不接触保险库。 */
final class PasswordGenerator {
    private static final SecureRandom RANDOM = new SecureRandom();
    static final int MIN_LENGTH = 8, MAX_LENGTH = 64, DEFAULT_LENGTH = 24;
    // 低位到高位依次对应小写、大写、数字、符号，两个入口共用相同字符集。
    private static final String[] GROUPS = {
        "abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "0123456789", "!@#$%&*+-_=?.:"
    };
    static final int ALL_GROUPS = (1 << GROUPS.length) - 1;

    /** 从所选字符的并集中均匀抽样，缺少任一组时整串重抽，避免固定位置或字符组偏好。 */
    static String generate(int length, int groups) {
        if (length < MIN_LENGTH || length > MAX_LENGTH || groups == 0 || (groups & ~ALL_GROUPS) != 0)
            throw new IllegalArgumentException("请选择有效的密码长度和字符类型。");
        StringBuilder alphabet = new StringBuilder();
        int[] membership = new int[128];
        for (int i = 0; i < GROUPS.length; i++) {
            if ((groups & (1 << i)) == 0) continue;
            alphabet.append(GROUPS[i]);
            for (int j = 0; j < GROUPS[i].length(); j++) membership[GROUPS[i].charAt(j)] = 1 << i;
        }
        char[] result = new char[length];
        try {
            int present;
            do {
                present = 0;
                for (int i = 0; i < result.length; i++) {
                    char value = alphabet.charAt(RANDOM.nextInt(alphabet.length()));
                    result[i] = value;
                    present |= membership[value];
                }
            } while (present != groups);
            return new String(result);
        } finally { Arrays.fill(result, '\0'); }
    }
}
