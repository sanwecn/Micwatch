package android.net;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.Closeable;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.concurrent.atomic.AtomicBoolean;

public class LocalSocket implements Closeable {
    public final AtomicBoolean closed = new AtomicBoolean(false);
    private final Credentials peerCredentials;
    private final IOException peerCredentialsError;
    private final InputStream in;
    private final OutputStream out;

    public LocalSocket() {
        this(null, null, new ByteArrayInputStream(new byte[0]), new ByteArrayOutputStream());
    }

    public LocalSocket(Credentials peerCredentials, InputStream in, OutputStream out) {
        this(peerCredentials, null, in, out);
    }

    public LocalSocket(IOException peerCredentialsError, InputStream in, OutputStream out) {
        this(null, peerCredentialsError, in, out);
    }

    private LocalSocket(
            Credentials peerCredentials,
            IOException peerCredentialsError,
            InputStream in,
            OutputStream out) {
        this.peerCredentials = peerCredentials;
        this.peerCredentialsError = peerCredentialsError;
        this.in = in != null ? in : new ByteArrayInputStream(new byte[0]);
        this.out = out != null ? out : new ByteArrayOutputStream();
    }

    public Credentials getPeerCredentials() throws IOException {
        if (peerCredentialsError != null) {
            throw peerCredentialsError;
        }
        return peerCredentials;
    }

    public InputStream getInputStream() throws IOException {
        if (closed.get()) {
            throw new IOException("LocalSocket closed");
        }
        return in;
    }

    public OutputStream getOutputStream() throws IOException {
        if (closed.get()) {
            throw new IOException("LocalSocket closed");
        }
        return out;
    }

    public void shutdownInput() throws IOException {}

    public void shutdownOutput() throws IOException {}

    @Override
    public void close() throws IOException {
        if (closed.compareAndSet(false, true)) {
            try {
                in.close();
            } catch (IOException ignored) {}
            try {
                out.close();
            } catch (IOException ignored) {}
        }
    }
}
