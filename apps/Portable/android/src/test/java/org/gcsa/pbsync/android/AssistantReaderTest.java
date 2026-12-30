package org.gcsa.pbsync.android;

import java.io.IOException;
import java.util.List;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;
import okhttp3.OkHttpClient;
import org.junit.Test;
import static org.junit.Assert.*;
import static java.util.concurrent.TimeUnit.SECONDS;

/** 在应用拦截器内阻塞全部工作线程，不解析域名或联网。验证排队任务和请求的共同取消边界。 */
public class AssistantReaderTest {
    private void interruptBatch(boolean close) throws Exception {
        CountDownLatch started = new CountDownLatch(4), release = new CountDownLatch(1);
        AtomicInteger calls = new AtomicInteger();
        OkHttpClient client = new OkHttpClient.Builder().addInterceptor(chain -> {
            calls.incrementAndGet();
            started.countDown();
            try { release.await(10, SECONDS); }
            catch (InterruptedException e) { Thread.currentThread().interrupt(); }
            throw new IOException("模拟取消");
        }).build();
        ExecutorService caller = Executors.newSingleThreadExecutor();
        try (AssistantReader reader = new AssistantReader(client)) {
            String url = "https://example.invalid/";
            Future<?> result = caller.submit(() -> reader.read(List.of(
                url + 1, url + 2, url + 3, url + 4, url + 5, url + 6)));
            assertTrue(started.await(5, SECONDS));
            if (close) reader.close();
            else reader.cancel();
            ExecutionException failure = assertThrows(ExecutionException.class, () -> result.get(3, SECONDS));
            assertTrue(failure.getCause() instanceof CancellationException);
            assertEquals(4, calls.get());
            release.countDown();
            if (close) {
                assertThrows(CancellationException.class, () -> reader.read(List.of(url)));
            } else {
                // 重新确认后可继续阅读，同一地址只提交一次，仍按输入返回两项。
                assertEquals(2, reader.read(List.of(url, url)).size());
                assertEquals(5, calls.get());
            }
        } finally {
            release.countDown();
            caller.shutdownNow();
        }
    }

    @Test public void closingReleasesQueuedReaders() throws Exception { interruptBatch(true); }
    @Test public void cancellationAllowsNextBatch() throws Exception { interruptBatch(false); }
}
