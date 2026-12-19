package org.gcsa.pbsync.android;

import org.junit.Test;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

/** 用 Android 9 的公开方法签名验证旧设备能力检测，不依赖测试机器的指纹硬件。 */
public class BiometricUnlockTest {
    public static class FingerprintService {
        private final boolean enrolled;

        FingerprintService(boolean enrolled) {
            this.enrolled = enrolled;
        }

        public boolean hasEnrolledFingerprints() {
            return enrolled;
        }
    }

    /** 不同库具有稳定的独立槽位；旧版本只有原位置能继续使用已登记的密钥。 */
    @Test public void keepsLegacyUnlockBoundToTheOriginalVault() {
        String first = "/profile/first.gsync", second = "/profile/second.gsync";
        String legacy = "org.gcsa.pbsync.bio.v1.bookmarks";
        String secondAlias = BiometricUnlock.keyAlias(second, first);
        assertTrue(legacy.equals(BiometricUnlock.keyAlias(first, first)));
        assertFalse(legacy.equals(secondAlias));
        assertTrue(secondAlias.equals(BiometricUnlock.keyAlias(second, null)));
        assertFalse(secondAlias.equals(BiometricUnlock.keyAlias(first, null)));
        assertFalse(secondAlias.contains("second.gsync"));
    }

    @Test public void offersBiometricsOnlyWithAnEnrolledFingerprint() {
        assertTrue(BiometricUnlock.hasEnrolledFingerprintOnApi28(new FingerprintService(true)));
        assertFalse(BiometricUnlock.hasEnrolledFingerprintOnApi28(new FingerprintService(false)));
    }

    @Test public void unavailableServiceKeepsPasswordFallback() {
        assertFalse(BiometricUnlock.hasEnrolledFingerprintOnApi28(null));
        assertFalse(BiometricUnlock.hasEnrolledFingerprintOnApi28(new Object()));
        FingerprintService denied = new FingerprintService(true) {
            @Override public boolean hasEnrolledFingerprints() {
                throw new SecurityException();
            }
        };
        assertFalse(BiometricUnlock.hasEnrolledFingerprintOnApi28(denied));
    }
}
