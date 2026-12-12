package org.gcsa.pbsync;

import java.util.Arrays;
import java.util.Base64;

/** 识别规范的 32 字节恢复密钥。返回值由调用方擦除，是否能解锁仍由保险库认证。 */
public final class RecoveryKey {
    private RecoveryKey() {}

    public static byte[] candidate(char[] credential) {
        if (credential == null || credential.length != 44 || credential[43] != '=') return null;
        String alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        byte[] ascii = new byte[44];
        try {
            for (int i = 0; i < 43; i++) {
                int digit = alphabet.indexOf(credential[i]);
                if (digit < 0 || (i == 42 && (digit & 3) != 0)) return null;
                ascii[i] = (byte) credential[i];
            }
            ascii[43] = '=';
            return Base64.getDecoder().decode(ascii);
        } finally { Arrays.fill(ascii, (byte) 0); }
    }
}
