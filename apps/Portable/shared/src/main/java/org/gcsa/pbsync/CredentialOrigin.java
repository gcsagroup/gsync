package org.gcsa.pbsync;

import java.net.URI;
import java.net.URISyntaxException;
import java.util.Locale;

/** 本地与远端登录索引的 HTTPS 来源规则。仅生成站点键，不发起请求或读取账号内容。 */
public final class CredentialOrigin {
    private CredentialOrigin() {}

    /** 从完整网址提取来源，合并默认端口。空串代表不可索引，不能作为查询键。 */
    public static String of(String address) {
        if (address == null || address.isEmpty()) return "";
        try {
            URI uri = new URI(address);
            if (!"https".equalsIgnoreCase(uri.getScheme()) || uri.getHost() == null ||
                uri.getRawUserInfo() != null || uri.getRawAuthority().endsWith(":")) return "";
            int port = uri.getPort();
            if (port == 0 || port > 65535) return "";
            return "https://" + uri.getHost().toLowerCase(Locale.ROOT) + (port < 0 || port == 443 ? "" : ":" + port);
        } catch (URISyntaxException invalid) {
            return "";
        }
    }

    /** 查询只接受调用方已规范化的来源，拒绝路径、显式默认端口和无效端口。 */
    public static boolean isCanonical(String origin) {
        return origin != null && !origin.isEmpty() && origin.equals(of(origin));
    }
}
