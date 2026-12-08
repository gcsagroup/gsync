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
