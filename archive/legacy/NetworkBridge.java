// overlay-java/dev/libtool/rewrite/NetworkBridge.java
package dev.libtool.rewrite;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.FilterInputStream;
import java.io.FilterOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.net.CacheRequest;
import java.net.CacheResponse;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.Proxy;
import java.net.ProxySelector;
import java.net.ResponseCache;
import java.net.Socket;
import java.net.SocketAddress;
import java.net.URI;
import java.net.URL;
import java.net.URLConnection;
import java.net.URLStreamHandler;
import java.net.URLStreamHandlerFactory;
import java.nio.charset.StandardCharsets;
import java.security.Permission;
import java.security.Principal;
import java.security.cert.Certificate;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import javax.net.ssl.HostnameVerifier;
import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLPeerUnverifiedException;
import javax.net.ssl.SSLSocketFactory;

/**
 * Android ART HTTP/TLS bridge matching LibTool's platform-layer interception.
 * Combines URLStreamHandler wrapping (full request/response/rewrite/block/mock),
 * ProxySelector observation (OkHttp3/Retrofit route discovery), ResponseCache
 * observation, and HttpsURLConnection default SSLSocketFactory observation.
 */
public final class NetworkBridge {
    private static final int MAX_CAPTURE_BODY = 262144;
    private static final int MAX_REWRITE_BODY = 2 * 1024 * 1024;
    private static final ThreadLocal<Boolean> IN_BRIDGE = ThreadLocal.withInitial(() -> Boolean.FALSE);

    private static volatile boolean nativeReady;
    private static Method mHandlerOpen1;
    private static Method mHandlerOpen2;
    private static Method mHandlerDefaultPort;
    private static Method mHandlerToExternal;

    private static native boolean nativeShouldBypass();
    private static native boolean nativeIsActive();
    private static native boolean nativeNeedsResponseRewrite(long recId);
    private static native long nativeOnRequestBegin(
        String method, String url, String reqHeadersText, byte[] reqBody, int reqBodyLen, String[] outCtrl);
    private static native void nativeOnRequestBody(long recId, byte[] body, int len);
    private static native byte[] nativeTransformResponseBody(long recId, byte[] body, int len);
    private static native void nativeOnResponseComplete(
        long recId, int status, String statusMsg, String respHeadersText, byte[] body, int len, String error);
    private static native void nativeOnHostHint(String source, String url);

    private NetworkBridge() {}

    /** Installs all available Java HTTP/TLS hooks cleanly and idempotently. */
    public static synchronized int install() {
        nativeReady = true;
        int flags = 0;
        if (installUrlHandlers()) flags |= 1;
        if (installProxySelector()) flags |= 2;
        if (installResponseCache()) flags |= 4;
        if (installDefaultSslFactory()) flags |= 8;
        return flags;
    }

    private static boolean shouldSkipUrl(String url) {
        if (!nativeReady || url == null || url.isEmpty()) return true;
        if (Boolean.TRUE.equals(IN_BRIDGE.get())) return true;
        try {
            String low = url.toLowerCase(Locale.US);
            if (low.startsWith("http://127.0.0.1") || low.startsWith("https://127.0.0.1")
                || low.startsWith("http://localhost") || low.startsWith("https://localhost")
                || low.startsWith("http://[::1]") || low.startsWith("https://[::1]")) {
                return true;
            }
            return nativeShouldBypass() || !nativeIsActive();
        } catch (Throwable ignored) {
            return true;
        }
    }

    private static boolean isHttpScheme(String scheme) {
        return "http".equalsIgnoreCase(scheme) || "https".equalsIgnoreCase(scheme)
            || "ws".equalsIgnoreCase(scheme) || "wss".equalsIgnoreCase(scheme);
    }

    private static void reportHostHint(String source, String url) {
        if (!nativeReady || url == null || url.isEmpty() || Boolean.TRUE.equals(IN_BRIDGE.get())) return;
        try {
            IN_BRIDGE.set(Boolean.TRUE);
            if (!shouldSkipUrl(url)) nativeOnHostHint(source, url);
        } catch (Throwable ignored) {
        } finally {
            IN_BRIDGE.set(Boolean.FALSE);
        }
    }

    private static Field findDeclaredField(Class<?> cls, String name, Class<?> fallbackType) {
        try {
            Field f = cls.getDeclaredField(name);
            f.setAccessible(true);
            return f;
        } catch (Throwable ignored) {
        }
        if (fallbackType != null) {
            try {
                for (Field f : cls.getDeclaredFields()) {
                    if (fallbackType.isAssignableFrom(f.getType())) {
                        f.setAccessible(true);
                        return f;
                    }
                }
            } catch (Throwable ignored) {
            }
        }
        return null;
    }

    private static void initHandlerReflection() throws Throwable {
        if (mHandlerOpen1 != null) return;
        mHandlerOpen1 = URLStreamHandler.class.getDeclaredMethod("openConnection", URL.class);
        mHandlerOpen1.setAccessible(true);
        mHandlerOpen2 = URLStreamHandler.class.getDeclaredMethod("openConnection", URL.class, Proxy.class);
        mHandlerOpen2.setAccessible(true);
        mHandlerDefaultPort = URLStreamHandler.class.getDeclaredMethod("getDefaultPort");
        mHandlerDefaultPort.setAccessible(true);
        mHandlerToExternal = URLStreamHandler.class.getDeclaredMethod("toExternalForm", URL.class);
        mHandlerToExternal.setAccessible(true);
    }

    @SuppressWarnings("unchecked")
    private static boolean installUrlHandlers() {
        try {
            initHandlerReflection();
            URL probeHttp = new URL("http://127.0.0.1/");
            URL probeHttps = new URL("https://127.0.0.1/");
            Field handlerField = findDeclaredField(URL.class, "handler", URLStreamHandler.class);
            Field handlersField = findDeclaredField(URL.class, "handlers", Map.class);
            if (handlerField == null || handlersField == null) return false;

            Object hHttp = handlerField.get(probeHttp);
            Object hHttps = handlerField.get(probeHttps);
            Object mapObj = handlersField.get(null);
            if (!(mapObj instanceof Map)) return false;

            Map<String, URLStreamHandler> handlers = (Map<String, URLStreamHandler>) mapObj;
            URLStreamHandler httpWrapper = null;
            URLStreamHandler httpsWrapper = null;

            if (hHttp instanceof InterceptingHandler) {
                httpWrapper = (URLStreamHandler) hHttp;
            } else if (hHttp instanceof URLStreamHandler) {
                httpWrapper = new InterceptingHandler("http", (URLStreamHandler) hHttp);
                handlers.put("http", httpWrapper);
            }

            if (hHttps instanceof InterceptingHandler) {
                httpsWrapper = (URLStreamHandler) hHttps;
            } else if (hHttps instanceof URLStreamHandler) {
                httpsWrapper = new InterceptingHandler("https", (URLStreamHandler) hHttps);
                handlers.put("https", httpsWrapper);
            }

            Field factoryField = findDeclaredField(URL.class, "factory", URLStreamHandlerFactory.class);
            if (factoryField != null) {
                Object curFactory = factoryField.get(null);
                if (curFactory instanceof URLStreamHandlerFactory && !(curFactory instanceof InterceptingFactory)) {
                    factoryField.set(null, new InterceptingFactory(
                        (URLStreamHandlerFactory) curFactory, httpWrapper, httpsWrapper));
                }
            }
            return httpWrapper != null || httpsWrapper != null;
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static boolean installProxySelector() {
        try {
            ProxySelector cur = ProxySelector.getDefault();
            if (!(cur instanceof InterceptingProxySelector)) {
                ProxySelector.setDefault(new InterceptingProxySelector(cur));
            }
            return true;
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static boolean installResponseCache() {
        try {
            ResponseCache cur = ResponseCache.getDefault();
            if (!(cur instanceof InterceptingResponseCache)) {
                ResponseCache.setDefault(new InterceptingResponseCache(cur));
            }
            return true;
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static boolean installDefaultSslFactory() {
        try {
            SSLSocketFactory cur = HttpsURLConnection.getDefaultSSLSocketFactory();
            if (cur != null && !(cur instanceof InterceptingSSLSocketFactory)) {
                HttpsURLConnection.setDefaultSSLSocketFactory(new InterceptingSSLSocketFactory(cur));
            }
            return true;
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static IOException unwrapIoException(Throwable t) {
        if (t instanceof InvocationTargetException && t.getCause() != null) t = t.getCause();
        if (t instanceof IOException) return (IOException) t;
        if (t instanceof RuntimeException) throw (RuntimeException) t;
        if (t instanceof Error) throw (Error) t;
        return new IOException("Handler invocation failed", t);
    }

    private static final class InterceptingFactory implements URLStreamHandlerFactory {
        private final URLStreamHandlerFactory delegate;
        private final URLStreamHandler httpWrapper;
        private final URLStreamHandler httpsWrapper;

        InterceptingFactory(URLStreamHandlerFactory delegate, URLStreamHandler httpW, URLStreamHandler httpsW) {
            this.delegate = delegate;
            this.httpWrapper = httpW;
            this.httpsWrapper = httpsW;
        }

        @Override
        public URLStreamHandler createURLStreamHandler(String protocol) {
            if ("http".equalsIgnoreCase(protocol) && httpWrapper != null) return httpWrapper;
            if ("https".equalsIgnoreCase(protocol) && httpsWrapper != null) return httpsWrapper;
            return delegate != null ? delegate.createURLStreamHandler(protocol) : null;
        }
    }

    private static final class InterceptingHandler extends URLStreamHandler {
        private final String scheme;
        private final URLStreamHandler delegate;

        InterceptingHandler(String scheme, URLStreamHandler delegate) {
            this.scheme = scheme;
            this.delegate = delegate;
        }

        @Override
        protected int getDefaultPort() {
            try {
                if (mHandlerDefaultPort != null) return (Integer) mHandlerDefaultPort.invoke(delegate);
            } catch (Throwable ignored) {
            }
            return "https".equals(scheme) ? 443 : 80;
        }

        @Override
        protected String toExternalForm(URL u) {
            try {
                if (mHandlerToExternal != null) return (String) mHandlerToExternal.invoke(delegate, u);
            } catch (Throwable ignored) {
            }
            return super.toExternalForm(u);
        }

        @Override
        protected URLConnection openConnection(URL u) throws IOException {
            return wrapConnection(u, null);
        }

        @Override
        protected URLConnection openConnection(URL u, Proxy p) throws IOException {
            return wrapConnection(u, p);
        }

        private URLConnection wrapConnection(URL u, Proxy p) throws IOException {
            URLConnection raw;
            try {
                raw = (p == null)
                    ? (URLConnection) mHandlerOpen1.invoke(delegate, u)
                    : (URLConnection) mHandlerOpen2.invoke(delegate, u, p);
            } catch (Throwable t) {
                throw unwrapIoException(t);
            }
            String uStr = u != null ? u.toString() : "";
            if (shouldSkipUrl(uStr)) return raw;
            if (raw instanceof HttpsURLConnection) {
                return new InterceptingHttpsConnection(u, (HttpsURLConnection) raw);
            }
            if (raw instanceof HttpURLConnection) {
                return new InterceptingHttpConnection(u, (HttpURLConnection) raw);
            }
            return raw;
        }
    }

    private static final class InterceptingProxySelector extends ProxySelector {
        private final ProxySelector delegate;

        InterceptingProxySelector(ProxySelector delegate) {
            this.delegate = delegate;
        }

        @Override
        public List<Proxy> select(URI uri) {
            if (uri != null && isHttpScheme(uri.getScheme())) {
                reportHostHint("okhttp", uri.toString());
            }
            if (delegate != null) return delegate.select(uri);
            return Collections.singletonList(Proxy.NO_PROXY);
        }

        @Override
        public void connectFailed(URI uri, SocketAddress sa, IOException ioe) {
            if (delegate != null) delegate.connectFailed(uri, sa, ioe);
        }
    }

    private static final class InterceptingResponseCache extends ResponseCache {
        private final ResponseCache delegate;

        InterceptingResponseCache(ResponseCache delegate) {
            this.delegate = delegate;
        }

        @Override
        public CacheResponse get(URI uri, String rqstMethod, Map<String, List<String>> rqstHeaders) throws IOException {
            if (uri != null && isHttpScheme(uri.getScheme())) {
                reportHostHint("java-cache", uri.toString());
            }
            return delegate != null ? delegate.get(uri, rqstMethod, rqstHeaders) : null;
        }

        @Override
        public CacheRequest put(URI uri, URLConnection conn) throws IOException {
            if (uri != null && isHttpScheme(uri.getScheme())) {
                reportHostHint("java-cache", uri.toString());
            }
            return delegate != null ? delegate.put(uri, conn) : null;
        }
    }

    private static final class InterceptingSSLSocketFactory extends SSLSocketFactory {
        private final SSLSocketFactory delegate;

        InterceptingSSLSocketFactory(SSLSocketFactory delegate) {
            this.delegate = delegate;
        }

        private void hintHost(String host, int port) {
            if (host == null || host.isEmpty()) return;
            String url = "https://" + host + (port > 0 && port != 443 ? (":" + port) : "") + "/";
            reportHostHint("tls-java", url);
        }

        @Override
        public String[] getDefaultCipherSuites() {
            return delegate.getDefaultCipherSuites();
        }

        @Override
        public String[] getSupportedCipherSuites() {
            return delegate.getSupportedCipherSuites();
        }

        @Override
        public Socket createSocket() throws IOException {
            return delegate.createSocket();
        }

        @Override
        public Socket createSocket(Socket s, String host, int port, boolean autoClose) throws IOException {
            hintHost(host, port);
            return delegate.createSocket(s, host, port, autoClose);
        }

        @Override
        public Socket createSocket(String host, int port) throws IOException {
            hintHost(host, port);
            return delegate.createSocket(host, port);
        }

        @Override
        public Socket createSocket(String host, int port, InetAddress localHost, int localPort) throws IOException {
            hintHost(host, port);
            return delegate.createSocket(host, port, localHost, localPort);
        }

        @Override
        public Socket createSocket(InetAddress host, int port) throws IOException {
            if (host != null) hintHost(host.getHostName(), port);
            return delegate.createSocket(host, port);
        }

        @Override
        public Socket createSocket(InetAddress address, int port, InetAddress localAddress, int localPort)
            throws IOException {
            if (address != null) hintHost(address.getHostName(), port);
            return delegate.createSocket(address, port, localAddress, localPort);
        }
    }

    private static final class HeaderPair {
        String name;
        String value;
        HeaderPair(String name, String value) {
            this.name = name;
            this.value = value;
        }
    }

    private static final class ConnDelegate {
        private final HttpURLConnection inner;
        private final List<HeaderPair> reqHeaders = new ArrayList<>();
        private final ByteArrayOutputStream reqCapture = new ByteArrayOutputStream();
        private long recId;
        private boolean requestBegun;
        private boolean requestBodyFlushed;
        private boolean replaceReqBody;
        private byte[] replaceReqBodyBytes = new byte[0];
        private boolean mocked;
        private int mockStatus = 200;
        private String mockStatusText = "OK";
        private byte[] mockBody = new byte[0];
        private Map<String, List<String>> mockHeaders = Collections.emptyMap();
        private boolean respCompleted;
        private int lastStatus;
        private String lastStatusMsg = "";
        private String lastRespHeaders = "";
        private ByteArrayOutputStream respCapture;
        private boolean needsRewrite;

        ConnDelegate(HttpURLConnection inner) {
            this.inner = inner;
        }

        void setRequestProperty(String key, String value) {
            inner.setRequestProperty(key, value);
            if (key == null) return;
            for (int i = reqHeaders.size() - 1; i >= 0; --i) {
                if (reqHeaders.get(i).name.equalsIgnoreCase(key)) reqHeaders.remove(i);
            }
            if (value != null) reqHeaders.add(new HeaderPair(key, value));
        }

        void addRequestProperty(String key, String value) {
            inner.addRequestProperty(key, value);
            if (key != null && value != null) reqHeaders.add(new HeaderPair(key, value));
        }

        private String serializeReqHeaders() {
            StringBuilder sb = new StringBuilder();
            for (HeaderPair kv : reqHeaders) {
                sb.append(kv.name).append(": ").append(kv.value).append('\n');
            }
            return sb.toString();
        }

        private String serializeRespHeaders(Map<String, List<String>> map) {
            if (map == null || map.isEmpty()) return "";
            StringBuilder sb = new StringBuilder();
            for (Map.Entry<String, List<String>> e : map.entrySet()) {
                String k = e.getKey();
                if (k == null || e.getValue() == null) continue;
                for (String v : e.getValue()) {
                    sb.append(k).append(": ").append(v != null ? v : "").append('\n');
                }
            }
            return sb.toString();
        }

        private void applyHeaderInstructions(String directives) {
            if (directives == null || directives.isEmpty()) return;
            String[] lines = directives.split("\n");
            for (String line : lines) {
                if (line.startsWith("Set:")) {
                    String rest = line.substring(4);
                    int eq = rest.indexOf('=');
                    if (eq > 0) {
                        String n = rest.substring(0, eq);
                        String v = rest.substring(eq + 1);
                        try { inner.setRequestProperty(n, v); } catch (Throwable ignored) {}
                    }
                } else if (line.startsWith("Remove:")) {
                    String n = line.substring(7);
                    try { inner.setRequestProperty(n, ""); } catch (Throwable ignored) {}
                }
            }
        }

        private static Map<String, List<String>> parseMockHeaders(String raw) {
            Map<String, List<String>> out = new LinkedHashMap<>();
            if (raw == null || raw.isEmpty()) return Collections.unmodifiableMap(out);
            String[] lines = raw.split("\r?\n");
            for (String line : lines) {
                int col = line.indexOf(':');
                if (col <= 0) continue;
                String n = line.substring(0, col).trim();
                String v = line.substring(col + 1).trim();
                if (!n.isEmpty()) {
                    List<String> list = out.get(n);
                    if (list == null) {
                        list = new ArrayList<>(1);
                        out.put(n, list);
                    }
                    list.add(v);
                }
            }
            return Collections.unmodifiableMap(out);
        }

        private synchronized void ensureRequestBegun() throws IOException {
            if (requestBegun) return;
            requestBegun = true;
            String method = inner.getRequestMethod();
            String urlStr = inner.getURL() != null ? inner.getURL().toString() : "";
            if (shouldSkipUrl(urlStr)) return;

            String[] ctrl = new String[6];
            byte[] initialBody = reqCapture.toByteArray();
            try {
                recId = nativeOnRequestBegin(method, urlStr, serializeReqHeaders(), initialBody, initialBody.length, ctrl);
            } catch (Throwable ignored) {
                recId = 0;
            }
            if (ctrl[1] != null && !ctrl[1].isEmpty()) applyHeaderInstructions(ctrl[1]);
            int delayMs = 0;
            if ("block".equals(ctrl[0])) {
                respCompleted = true;
                throw new IOException("Blocked by LibTool Network rule");
            }
            if ("mock".equals(ctrl[0])) {
                mocked = true;
                try { mockStatus = Integer.parseInt(ctrl[4] != null ? ctrl[4] : "200"); } catch (Throwable ignored) { mockStatus = 200; }
                mockStatusText = mockStatus == 200 ? "OK" : ("HTTP " + mockStatus);
                mockHeaders = parseMockHeaders(ctrl[5]);
                mockBody = ctrl[3] != null ? ctrl[3].getBytes(StandardCharsets.UTF_8) : new byte[0];
                lastStatus = mockStatus;
                lastStatusMsg = mockStatusText;
                respCompleted = true;
                return;
            }
            if (ctrl[4] != null && !ctrl[4].isEmpty()) {
                try { delayMs = Integer.parseInt(ctrl[4]); } catch (Throwable ignored) {}
            }
            if (delayMs > 0) {
                try { Thread.sleep(Math.min(delayMs, 15000)); } catch (InterruptedException ignored) { Thread.currentThread().interrupt(); }
            }
            if ("1".equals(ctrl[2])) {
                replaceReqBody = true;
                replaceReqBodyBytes = ctrl[3] != null ? ctrl[3].getBytes(StandardCharsets.UTF_8) : new byte[0];
                try { inner.setRequestProperty("Content-Length", String.valueOf(replaceReqBodyBytes.length)); } catch (Throwable ignored) {}
            }
            if (recId > 0) {
                try { needsRewrite = nativeNeedsResponseRewrite(recId); } catch (Throwable ignored) {}
            }
        }

        private synchronized void flushCapturedRequestBody() throws IOException {
            if (requestBodyFlushed || recId <= 0 || mocked) return;
            requestBodyFlushed = true;
            if (replaceReqBody) {
                try (OutputStream realOut = inner.getOutputStream()) {
                    if (replaceReqBodyBytes.length > 0) realOut.write(replaceReqBodyBytes);
                }
                try { nativeOnRequestBody(recId, replaceReqBodyBytes, replaceReqBodyBytes.length); } catch (Throwable ignored) {}
                return;
            }
            if (reqCapture.size() > 0) {
                byte[] b = reqCapture.toByteArray();
                try { nativeOnRequestBody(recId, b, b.length); } catch (Throwable ignored) {}
            }
        }

        synchronized OutputStream getOutputStream() throws IOException {
            ensureRequestBegun();
            final OutputStream rawOut = (mocked || replaceReqBody) ? new ByteArrayOutputStream() : inner.getOutputStream();
            return new FilterOutputStream(rawOut) {
                @Override
                public void write(int b) throws IOException {
                    if (!replaceReqBody && reqCapture.size() < MAX_CAPTURE_BODY) reqCapture.write(b);
                    out.write(b);
                }

                @Override
                public void write(byte[] b, int off, int len) throws IOException {
                    if (b != null && len > 0 && !replaceReqBody) {
                        int avail = MAX_CAPTURE_BODY - reqCapture.size();
                        if (avail > 0) reqCapture.write(b, off, Math.min(len, avail));
                    }
                    out.write(b, off, len);
                }

                @Override
                public void close() throws IOException {
                    try {
                        super.close();
                    } finally {
                        flushCapturedRequestBody();
                    }
                }
            };
        }

        String getHeaderField(String name) {
            if (mocked) {
                if (name == null) return "HTTP/1.1 " + mockStatus + " " + mockStatusText;
                for (Map.Entry<String, List<String>> e : mockHeaders.entrySet()) {
                    if (e.getKey() != null && e.getKey().equalsIgnoreCase(name) && e.getValue() != null && !e.getValue().isEmpty()) {
                        return e.getValue().get(0);
                    }
                }
                return null;
            }
            return inner.getHeaderField(name);
        }

        void connect() throws IOException {
            ensureRequestBegun();
            flushCapturedRequestBody();
            if (!mocked) inner.connect();
        }

        int getResponseCode() throws IOException {
            ensureRequestBegun();
            flushCapturedRequestBody();
            if (mocked) return mockStatus;
            try {
                lastStatus = inner.getResponseCode();
                lastStatusMsg = inner.getResponseMessage();
                captureResponseHeadersSafe();
                return lastStatus;
            } catch (IOException e) {
                finishError(e);
                throw e;
            }
        }

        String getResponseMessage() throws IOException {
            ensureRequestBegun();
            flushCapturedRequestBody();
            if (mocked) return mockStatusText;
            lastStatusMsg = inner.getResponseMessage();
            return lastStatusMsg;
        }

        Map<String, List<String>> getHeaderFields() {
            if (mocked) return mockHeaders;
            Map<String, List<String>> h = inner.getHeaderFields();
            if (lastRespHeaders.isEmpty() && h != null && !h.isEmpty()) {
                lastRespHeaders = serializeRespHeaders(h);
            }
            return h;
        }

        private void captureResponseHeadersSafe() {
            if (!lastRespHeaders.isEmpty()) return;
            try {
                lastRespHeaders = serializeRespHeaders(inner.getHeaderFields());
            } catch (Throwable ignored) {
            }
        }

        synchronized InputStream getInputStream() throws IOException {
            ensureRequestBegun();
            flushCapturedRequestBody();
            if (mocked) return new ByteArrayInputStream(mockBody);
            InputStream raw;
            try {
                raw = inner.getInputStream();
            } catch (IOException e) {
                try { lastStatus = inner.getResponseCode(); lastStatusMsg = inner.getResponseMessage(); } catch (Throwable ignored) {}
                captureResponseHeadersSafe();
                finishError(e);
                throw e;
            }
            try {
                if (lastStatus == 0) {
                    lastStatus = inner.getResponseCode();
                    lastStatusMsg = inner.getResponseMessage();
                }
                captureResponseHeadersSafe();
            } catch (Throwable ignored) {
            }
            return wrapResponseStream(raw);
        }

        synchronized InputStream getErrorStream() {
            if (mocked) return mockStatus >= 400 ? new ByteArrayInputStream(mockBody) : null;
            InputStream err = inner.getErrorStream();
            if (err == null) return null;
            captureResponseHeadersSafe();
            try {
                return wrapResponseStream(err);
            } catch (IOException ignored) {
                return err;
            }
        }

        private InputStream wrapResponseStream(InputStream raw) throws IOException {
            if (raw == null || recId <= 0) return raw;
            if (needsRewrite) {
                byte[] full = readBounded(raw, MAX_REWRITE_BODY);
                byte[] modified = null;
                try { modified = nativeTransformResponseBody(recId, full, full.length); } catch (Throwable ignored) {}
                byte[] outBytes = (modified != null) ? modified : full;
                finishSuccess(outBytes, Math.min(outBytes.length, MAX_CAPTURE_BODY));
                return new ByteArrayInputStream(outBytes);
            }
            respCapture = new ByteArrayOutputStream();
            return new FilterInputStream(raw) {
                @Override
                public int read() throws IOException {
                    int b = in.read();
                    if (b < 0) {
                        finishFromCapture();
                    } else if (respCapture.size() < MAX_CAPTURE_BODY) {
                        respCapture.write(b);
                    }
                    return b;
                }

                @Override
                public int read(byte[] b, int off, int len) throws IOException {
                    int n = in.read(b, off, len);
                    if (n < 0) {
                        finishFromCapture();
                    } else if (n > 0 && respCapture != null) {
                        int avail = MAX_CAPTURE_BODY - respCapture.size();
                        if (avail > 0) respCapture.write(b, off, Math.min(n, avail));
                    }
                    return n;
                }

                @Override
                public void close() throws IOException {
                    try {
                        super.close();
                    } finally {
                        finishFromCapture();
                    }
                }
            };
        }

        private static byte[] readBounded(InputStream in, int maxBytes) throws IOException {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int total = 0;
            while (total < maxBytes) {
                int r = in.read(buf, 0, Math.min(buf.length, maxBytes - total));
                if (r < 0) break;
                out.write(buf, 0, r);
                total += r;
            }
            try { in.close(); } catch (Throwable ignored) {}
            return out.toByteArray();
        }

        synchronized void finishFromCapture() {
            if (respCompleted || recId <= 0) return;
            respCompleted = true;
            byte[] b = respCapture != null ? respCapture.toByteArray() : new byte[0];
            finishSuccess(b, b.length);
        }

        private void finishSuccess(byte[] body, int len) {
            respCompleted = true;
            if (recId <= 0) return;
            try {
                nativeOnResponseComplete(recId, lastStatus, lastStatusMsg != null ? lastStatusMsg : "",
                    lastRespHeaders, body, len, "");
            } catch (Throwable ignored) {
            }
        }

        private void finishError(IOException e) {
            if (respCompleted || recId <= 0) return;
            respCompleted = true;
            String msg = e != null && e.getMessage() != null ? e.getMessage() : "IOException";
            try {
                nativeOnResponseComplete(recId, lastStatus, lastStatusMsg != null ? lastStatusMsg : "",
                    lastRespHeaders, null, 0, msg);
            } catch (Throwable ignored) {
            }
        }

        synchronized void disconnect() {
            if (requestBegun && !respCompleted) {
                try { flushCapturedRequestBody(); } catch (IOException ignored) {}
                captureResponseHeadersSafe();
                finishFromCapture();
            }
            if (!mocked) inner.disconnect();
        }
    }

    private static final class InterceptingHttpConnection extends HttpURLConnection {
        private final HttpURLConnection inner;
        private final ConnDelegate d;

        InterceptingHttpConnection(URL u, HttpURLConnection inner) {
            super(u);
            this.inner = inner;
            this.d = new ConnDelegate(inner);
            this.method = inner.getRequestMethod();
        }

        @Override public void disconnect() { d.disconnect(); }
        @Override public boolean usingProxy() { return inner.usingProxy(); }
        @Override public void connect() throws IOException { d.connect(); connected = true; }
        @Override public OutputStream getOutputStream() throws IOException { return d.getOutputStream(); }
        @Override public InputStream getInputStream() throws IOException { return d.getInputStream(); }
        @Override public InputStream getErrorStream() { return d.getErrorStream(); }
        @Override public int getResponseCode() throws IOException { return d.getResponseCode(); }
        @Override public String getResponseMessage() throws IOException { return d.getResponseMessage(); }
        @Override public Map<String, List<String>> getHeaderFields() { return d.getHeaderFields(); }
        @Override public void setRequestMethod(String m) throws java.net.ProtocolException { inner.setRequestMethod(m); this.method = m; }
        @Override public String getRequestMethod() { return inner.getRequestMethod(); }
        @Override public void setInstanceFollowRedirects(boolean f) { inner.setInstanceFollowRedirects(f); this.instanceFollowRedirects = f; }
        @Override public boolean getInstanceFollowRedirects() { return inner.getInstanceFollowRedirects(); }
        @Override public void setFixedLengthStreamingMode(int len) { inner.setFixedLengthStreamingMode(len); this.fixedContentLength = len; }
        @Override public void setFixedLengthStreamingMode(long len) { inner.setFixedLengthStreamingMode(len); this.fixedContentLengthLong = len; }
        @Override public void setChunkedStreamingMode(int chunklen) { inner.setChunkedStreamingMode(chunklen); this.chunkLength = chunklen; }
        @Override public void setRequestProperty(String k, String v) { d.setRequestProperty(k, v); }
        @Override public void addRequestProperty(String k, String v) { d.addRequestProperty(k, v); }
        @Override public String getRequestProperty(String k) { return inner.getRequestProperty(k); }
        @Override public Map<String, List<String>> getRequestProperties() { return inner.getRequestProperties(); }
        @Override public void setConnectTimeout(int t) { inner.setConnectTimeout(t); }
        @Override public int getConnectTimeout() { return inner.getConnectTimeout(); }
        @Override public void setReadTimeout(int t) { inner.setReadTimeout(t); }
        @Override public int getReadTimeout() { return inner.getReadTimeout(); }
        @Override public void setUseCaches(boolean u) { inner.setUseCaches(u); }
        @Override public boolean getUseCaches() { return inner.getUseCaches(); }
        @Override public void setDefaultUseCaches(boolean u) { inner.setDefaultUseCaches(u); }
        @Override public boolean getDefaultUseCaches() { return inner.getDefaultUseCaches(); }
        @Override public void setDoInput(boolean dIn) { inner.setDoInput(dIn); }
        @Override public boolean getDoInput() { return inner.getDoInput(); }
        @Override public void setDoOutput(boolean dOut) { inner.setDoOutput(dOut); }
        @Override public boolean getDoOutput() { return inner.getDoOutput(); }
        @Override public void setAllowUserInteraction(boolean a) { inner.setAllowUserInteraction(a); }
        @Override public boolean getAllowUserInteraction() { return inner.getAllowUserInteraction(); }
        @Override public void setIfModifiedSince(long s) { inner.setIfModifiedSince(s); }
        @Override public long getIfModifiedSince() { return inner.getIfModifiedSince(); }
        @Override public String getHeaderField(int n) { return inner.getHeaderField(n); }
        @Override public String getHeaderField(String n) { return d.getHeaderField(n); }
        @Override public String getHeaderFieldKey(int n) { return inner.getHeaderFieldKey(n); }
        @Override public long getHeaderFieldDate(String n, long def) { return inner.getHeaderFieldDate(n, def); }
        @Override public int getHeaderFieldInt(String n, int def) { return inner.getHeaderFieldInt(n, def); }
        @Override public long getHeaderFieldLong(String n, long def) { return inner.getHeaderFieldLong(n, def); }
        @Override public String getContentEncoding() { return inner.getContentEncoding(); }
        @Override public int getContentLength() { return inner.getContentLength(); }
        @Override public long getContentLengthLong() { return inner.getContentLengthLong(); }
        @Override public String getContentType() { return inner.getContentType(); }
        @Override public long getDate() { return inner.getDate(); }
        @Override public long getExpiration() { return inner.getExpiration(); }
        @Override public long getLastModified() { return inner.getLastModified(); }
        @Override public Object getContent() throws IOException { return inner.getContent(); }
        @Override @SuppressWarnings("rawtypes") public Object getContent(Class[] c) throws IOException { return inner.getContent(c); }
        @Override public Permission getPermission() throws IOException { return inner.getPermission(); }
        @Override public URL getURL() { return inner.getURL(); }
        @Override public String toString() { return inner.toString(); }
    }

    private static final class InterceptingHttpsConnection extends HttpsURLConnection {
        private final HttpsURLConnection inner;
        private final ConnDelegate d;

        InterceptingHttpsConnection(URL u, HttpsURLConnection inner) {
            super(u);
            this.inner = inner;
            this.d = new ConnDelegate(inner);
            this.method = inner.getRequestMethod();
        }

        @Override public String getCipherSuite() { return inner.getCipherSuite(); }
        @Override public Certificate[] getLocalCertificates() { return inner.getLocalCertificates(); }
        @Override public Certificate[] getServerCertificates() throws SSLPeerUnverifiedException { return inner.getServerCertificates(); }
        @Override public Principal getPeerPrincipal() throws SSLPeerUnverifiedException { return inner.getPeerPrincipal(); }
        @Override public Principal getLocalPrincipal() { return inner.getLocalPrincipal(); }
        @Override public void setHostnameVerifier(HostnameVerifier v) { inner.setHostnameVerifier(v); }
        @Override public HostnameVerifier getHostnameVerifier() { return inner.getHostnameVerifier(); }
        @Override public void setSSLSocketFactory(SSLSocketFactory sf) { inner.setSSLSocketFactory(sf); }
        @Override public SSLSocketFactory getSSLSocketFactory() { return inner.getSSLSocketFactory(); }

        @Override public void disconnect() { d.disconnect(); }
        @Override public boolean usingProxy() { return inner.usingProxy(); }
        @Override public void connect() throws IOException { d.connect(); connected = true; }
        @Override public OutputStream getOutputStream() throws IOException { return d.getOutputStream(); }
        @Override public InputStream getInputStream() throws IOException { return d.getInputStream(); }
        @Override public InputStream getErrorStream() { return d.getErrorStream(); }
        @Override public int getResponseCode() throws IOException { return d.getResponseCode(); }
        @Override public String getResponseMessage() throws IOException { return d.getResponseMessage(); }
        @Override public Map<String, List<String>> getHeaderFields() { return d.getHeaderFields(); }
        @Override public void setRequestMethod(String m) throws java.net.ProtocolException { inner.setRequestMethod(m); this.method = m; }
        @Override public String getRequestMethod() { return inner.getRequestMethod(); }
        @Override public void setInstanceFollowRedirects(boolean f) { inner.setInstanceFollowRedirects(f); this.instanceFollowRedirects = f; }
        @Override public boolean getInstanceFollowRedirects() { return inner.getInstanceFollowRedirects(); }
        @Override public void setFixedLengthStreamingMode(int len) { inner.setFixedLengthStreamingMode(len); this.fixedContentLength = len; }
        @Override public void setFixedLengthStreamingMode(long len) { inner.setFixedLengthStreamingMode(len); this.fixedContentLengthLong = len; }
        @Override public void setChunkedStreamingMode(int chunklen) { inner.setChunkedStreamingMode(chunklen); this.chunkLength = chunklen; }
        @Override public void setRequestProperty(String k, String v) { d.setRequestProperty(k, v); }
        @Override public void addRequestProperty(String k, String v) { d.addRequestProperty(k, v); }
        @Override public String getRequestProperty(String k) { return inner.getRequestProperty(k); }
        @Override public Map<String, List<String>> getRequestProperties() { return inner.getRequestProperties(); }
        @Override public void setConnectTimeout(int t) { inner.setConnectTimeout(t); }
        @Override public int getConnectTimeout() { return inner.getConnectTimeout(); }
        @Override public void setReadTimeout(int t) { inner.setReadTimeout(t); }
        @Override public int getReadTimeout() { return inner.getReadTimeout(); }
        @Override public void setUseCaches(boolean u) { inner.setUseCaches(u); }
        @Override public boolean getUseCaches() { return inner.getUseCaches(); }
        @Override public void setDefaultUseCaches(boolean u) { inner.setDefaultUseCaches(u); }
        @Override public boolean getDefaultUseCaches() { return inner.getDefaultUseCaches(); }
        @Override public void setDoInput(boolean dIn) { inner.setDoInput(dIn); }
        @Override public boolean getDoInput() { return inner.getDoInput(); }
        @Override public void setDoOutput(boolean dOut) { inner.setDoOutput(dOut); }
        @Override public boolean getDoOutput() { return inner.getDoOutput(); }
        @Override public void setAllowUserInteraction(boolean a) { inner.setAllowUserInteraction(a); }
        @Override public boolean getAllowUserInteraction() { return inner.getAllowUserInteraction(); }
        @Override public void setIfModifiedSince(long s) { inner.setIfModifiedSince(s); }
        @Override public long getIfModifiedSince() { return inner.getIfModifiedSince(); }
        @Override public String getHeaderField(int n) { return inner.getHeaderField(n); }
        @Override public String getHeaderField(String n) { return d.getHeaderField(n); }
        @Override public String getHeaderFieldKey(int n) { return inner.getHeaderFieldKey(n); }
        @Override public long getHeaderFieldDate(String n, long def) { return inner.getHeaderFieldDate(n, def); }
        @Override public int getHeaderFieldInt(String n, int def) { return inner.getHeaderFieldInt(n, def); }
        @Override public long getHeaderFieldLong(String n, long def) { return inner.getHeaderFieldLong(n, def); }
        @Override public String getContentEncoding() { return inner.getContentEncoding(); }
        @Override public int getContentLength() { return inner.getContentLength(); }
        @Override public long getContentLengthLong() { return inner.getContentLengthLong(); }
        @Override public String getContentType() { return inner.getContentType(); }
        @Override public long getDate() { return inner.getDate(); }
        @Override public long getExpiration() { return inner.getExpiration(); }
        @Override public long getLastModified() { return inner.getLastModified(); }
        @Override public Object getContent() throws IOException { return inner.getContent(); }
        @Override @SuppressWarnings("rawtypes") public Object getContent(Class[] c) throws IOException { return inner.getContent(c); }
        @Override public Permission getPermission() throws IOException { return inner.getPermission(); }
        @Override public URL getURL() { return inner.getURL(); }
        @Override public String toString() { return inner.toString(); }
    }
}
