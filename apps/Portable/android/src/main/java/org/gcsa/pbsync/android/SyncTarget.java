package org.gcsa.pbsync.android;

import java.io.ByteArrayInputStream;
import java.net.URI;
import java.util.regex.Pattern;
import org.gcsa.pbsync.DavStorage;
import org.gcsa.pbsync.VaultException;
import org.gcsa.pbsync.VaultWire;
import org.json.JSONObject;
import org.xmlpull.v1.XmlPullParser;
import org.xmlpull.v1.XmlPullParserFactory;

/** 首次连接只读探测。已存在的清单仍需在确认时使用用户凭据验证真实性。 */
final class SyncTarget {
    private static final Pattern SUCCESS = Pattern.compile("HTTP/[0-9]+(?:\\.[0-9]+)?[ \\t]+200(?:[ \\t]+.*)?");

    static boolean inspect(DavStorage dav, String identity) throws Exception {
        var manifest = dav.objectRequest("manifest.pbv", null, null);
        if (manifest.code() == 200) {
            JSONObject header = (JSONObject)VaultWire.decode(manifest.data());
            if (!identity.equals(header.getString("id"))) throw new VaultException("这个文件夹里是另一个保险库，请换一个文件夹。");
            return true;
        }
        if (manifest.code() == 401 || manifest.code() == 403) throw new VaultException("请核对服务器账号和访问权限。");
        if (manifest.code() != 404) throw new VaultException("无法查看服务器上的保险库，请检查连接。");
        requireEmpty(dav.address(), dav.directoryListing());
        return false;
    }

    /** 缺清单时只接受一个 DAV 集合自身，拒绝子项、跨站响应、文档类型声明及截断清单。 */
    static void requireEmpty(String address, byte[] xml) throws Exception {
        XmlPullParserFactory factory = XmlPullParserFactory.newInstance();
        factory.setNamespaceAware(true);
        XmlPullParser parser = factory.newPullParser();
        // 禁止解析外部声明，仍逐个读取标记以拒绝包含文档类型的响应。
        if (parser.getFeature(XmlPullParser.FEATURE_PROCESS_DOCDECL))
            parser.setFeature(XmlPullParser.FEATURE_PROCESS_DOCDECL, false);
        parser.setInput(new ByteArrayInputStream(xml), null);
        URI root = URI.create(address);
        boolean self = false, confirmed = false;
        boolean collection = false, statusSeen = false, ok = false;
        String[] path = new String[33];
        int responses = 0;
        for (int type = parser.nextToken(); type != XmlPullParser.END_DOCUMENT; type = parser.nextToken()) {
            int depth = parser.getDepth();
            if (type == XmlPullParser.DOCDECL || depth >= path.length) throw invalid();
            // 目录类型和 200 必须来自同一组属性。其他属性的成功状态不能覆盖目录类型的失败。
            if (type == XmlPullParser.END_TAG && depth == 3
                    && "response".equals(path[2]) && "propstat".equals(path[3])) {
                if (collection && (!ok || confirmed)) throw invalid();
                confirmed |= collection;
            }
            if (type != XmlPullParser.START_TAG) continue;
            String name = "DAV:".equals(parser.getNamespace()) ? parser.getName() : "";
            path[depth] = name;
            if (depth == 1 && !"multistatus".equals(name)) throw invalid();
            if ("response".equals(name)) {
                if (depth != 2) throw invalid();
                if (++responses > 1) throw new VaultException("请选择空文件夹，或选择存有同一个保险库的文件夹。");
            }
            if (!"response".equals(path[2])) continue;
            if (depth == 3 && "href".equals(name)) {
                String href = parser.nextText().trim();
                if (self || href.isEmpty() || !root.equals(root.resolve(href))) throw invalid();
                self = true;
            }
            if (depth == 3 && "propstat".equals(name)) collection = statusSeen = ok = false;
            if (!"propstat".equals(path[3])) continue;
            if (depth == 4 && "status".equals(name)) {
                if (statusSeen) throw invalid();
                statusSeen = true;
                ok = SUCCESS.matcher(parser.nextText().trim()).matches();
            }
            if (depth == 6 && "prop".equals(path[4]) && "resourcetype".equals(path[5])
                    && "collection".equals(name)) collection = true;
        }
        if (responses != 1 || !self || !confirmed) throw invalid();
    }

    private static VaultException invalid() {
        return new VaultException("无法确认这个文件夹是否为空，请换一个文件夹。");
    }
}
