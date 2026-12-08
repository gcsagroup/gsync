package org.gcsa.pbsync;

// 一个已解锁保险库的两个视图共享此存储。实现须原子提交修订与索引，并拒绝过期事务。
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.List;

public interface RevisionBackend extends AutoCloseable {
    String name();
    byte[] deviceKey();
    long generation() throws Exception;
    long maxOrder(boolean books) throws Exception;
    JSONObject revision(boolean books,String id) throws Exception;
    JSONArray current(boolean books) throws Exception;
    List<SpaceSession.Entry> entries(boolean books, boolean deleted) throws Exception;
    void commit(boolean books,long generation,JSONArray revisions,int start) throws Exception;
    @Override void close();
}
