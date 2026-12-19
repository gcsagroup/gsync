package org.gcsa.pbsync.android;

import org.gcsa.pbsync.VaultException;
import org.junit.Test;

import java.io.FileNotFoundException;
import java.io.IOException;
import java.nio.file.AccessDeniedException;
import java.nio.file.NoSuchFileException;

import static org.junit.Assert.assertEquals;

/** 保险库界面只能显示固定的业务提示，不能把文件系统、文档提供方和网络异常原文带到界面。 */
public class VaultMessageTest {
    @Test public void hidesPrivateLocationAndProviderDetails() {
        String path = "/data/user/0/example/files/vaults/private.gsync";
        String unavailable = "无法访问文件，请检查位置和读写权限。";
        assertEquals(unavailable, MainActivity.message(new NoSuchFileException(path)));
        assertEquals(unavailable, MainActivity.message(new AccessDeniedException(path)));
        assertEquals(unavailable, MainActivity.message(new FileNotFoundException("content://private/document/123")));
        assertEquals(unavailable, MainActivity.message(new SecurityException("未授权读取 " + path)));
        assertEquals("操作未完成，请检查文件、网络和解锁材料。",
            MainActivity.message(new IOException("连接失败 https://private.example.test/vault/")));
    }

    /** 保留可操作的错误说明，底层原因仅供程序判断。 */
    @Test public void keepsApplicationFeedbackWithoutTheUnderlyingPath() {
        String feedback = "主密码错误或保险库文件损坏。";
        IOException failure = new VaultException(feedback, new IOException("/private/secret.gsync"));
        assertEquals(feedback, MainActivity.message(failure));
    }
}
