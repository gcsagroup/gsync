package org.gcsa.pbsync;

// 一个已解锁保险库的两个视图共享此存储。实现须原子提交修订与索引，并拒绝过期事务。
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.List;

public interface RevisionBackend extends AutoCloseable {
    String name();
    String identity();
    /** 不可变块按内容验证。备份遍历时同时返回当前版本与所有冲突、历史版本。 */
    String putChunk(String digest,byte[] data) throws Exception;
    byte[] getChunk(String digest,String ref) throws Exception;
    interface Visitor { void row(boolean books,boolean current,JSONObject revision) throws Exception; }
    void visitHistory(Visitor visitor) throws Exception;
    byte[] deviceKey();
    /** 补存当前库的恢复密钥前必须重新验证主密码。 */
    void verifyMasterPassword(char[] password) throws Exception;
    long generation() throws Exception;
    long maxOrder(boolean books) throws Exception;
    JSONObject revision(boolean books,String id) throws Exception;
    JSONArray current(boolean books) throws Exception;
    List<SpaceSession.Entry> entries(boolean books, boolean deleted) throws Exception;
    /** 读取指定目录在排序游标之后的一页，不展开条目正文。 */
    List<SpaceSession.Entry> directory(String parent,long order,String after,int limit) throws Exception;
    List<SpaceSession.Entry> folders() throws Exception;
    List<SpaceSession.Entry> site(String origin) throws Exception;
    default void commit(boolean books,long generation,JSONArray revisions,int start) throws Exception {
        commit(books, generation, revisions, start, null);
    }
    /** AI 确认依赖同一份目录及修订快照，取消或并发变更时整批放弃。 */
    void commit(boolean books,long generation,JSONArray revisions,int start,
                java.util.function.BooleanSupplier cancelled) throws Exception;
    @Override void close();
}
