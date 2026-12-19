package org.gcsa.pbsync;

import java.io.IOException;

/**
 * 保险库业务校验失败。提示只允许使用应用定义的文案，不能拼接路径、地址或第三方异常。
 * 保留 IOException 语义和原始原因供调用方判断失败类型，界面只读取安全提示。
 */
public class VaultException extends IOException {
    /** 业务规则拒绝操作时提供可直接展示的提示。 */
    public VaultException(String message) {
        super(message);
    }

    /** 封装底层失败，原始原因仅供程序判断，不参与提示拼接。 */
    public VaultException(String message, Throwable cause) {
        super(message, cause);
    }
}
