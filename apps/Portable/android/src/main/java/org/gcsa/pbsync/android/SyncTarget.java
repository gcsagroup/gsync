package org.gcsa.pbsync.android;

import android.util.Xml;
import java.io.ByteArrayInputStream;
import java.net.URI;
import org.gcsa.pbsync.DavStorage;
import org.gcsa.pbsync.VaultException;
import org.gcsa.pbsync.VaultWire;
import org.json.JSONObject;
import org.xmlpull.v1.XmlPullParser;

/** 首次连接只读探测。已存在的清单仍需在确认时使用用户凭据验证真实性。 */
final class SyncTarget {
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
        XmlPullParser parser = Xml.newPullParser();
        parser.setFeature(XmlPullParser.FEATURE_PROCESS_DOCDECL, false);
        parser.setInput(new ByteArrayInputStream(xml), null);
        URI root = URI.create(address);
        boolean self = false, collection = false, ok = false;
        int responses = 0;
        for (int type = parser.nextToken(); type != XmlPullParser.END_DOCUMENT; type = parser.nextToken()) {
            if (type == XmlPullParser.DOCDECL || parser.getDepth() > 32) throw invalid();
            if (type != XmlPullParser.START_TAG) continue;
            boolean dav = "DAV:".equals(parser.getNamespace());
            String name = parser.getName();
            if (parser.getDepth() == 1 && (!dav || !"multistatus".equals(name))) throw invalid();
            if (!dav) continue;
            if ("response".equals(name) && ++responses > 1)
                throw new VaultException("请选择空文件夹，或选择存有同一个保险库的文件夹。");
            if ("href".equals(name)) {
                String href = parser.nextText().trim();
                if (self || href.isEmpty() || !root.equals(root.resolve(href))) throw invalid();
                self = true;
            }
            if ("collection".equals(name)) collection = true;
            if ("status".equals(name) && parser.nextText().contains(" 200 ")) ok = true;
        }
        if (responses != 1 || !self || !collection || !ok) throw invalid();
    }

    private static VaultException invalid() {
        return new VaultException("无法确认这个文件夹是否为空，请换一个文件夹。");
    }
}
