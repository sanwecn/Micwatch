package com.nomi.watchmic;

import org.bouncycastle.tls.BasicTlsPSKIdentity;
import org.bouncycastle.tls.CipherSuite;
import org.bouncycastle.tls.DTLSClientProtocol;
import org.bouncycastle.tls.DTLSTransport;
import org.bouncycastle.tls.PSKTlsClient;
import org.bouncycastle.tls.ProtocolVersion;
import org.bouncycastle.tls.UDPTransport;
import org.bouncycastle.tls.crypto.impl.bc.BcTlsCrypto;

import java.io.Closeable;
import java.io.IOException;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Bidirectional DTLS 1.2 PSK client backed by BouncyCastle (bctls + bcprov) over a single
 * connected UDP DatagramSocket to the PC companion's UDP_DTLS_PORT (19679).
 */
public final class DtlsPskClient implements Closeable {
    private static final int[] SUPPORTED_CIPHER_SUITES = new int[] {
            CipherSuite.TLS_PSK_WITH_AES_256_GCM_SHA384,
            CipherSuite.TLS_PSK_WITH_AES_128_GCM_SHA256
    };

    private final DatagramSocket socket;
    private final DTLSTransport transport;
    private final InetAddress peerAddress;
    private final Object sendLock = new Object();
    private final AtomicBoolean closed = new AtomicBoolean(false);

    private DtlsPskClient(DatagramSocket socket, DTLSTransport transport, InetAddress peerAddress) {
        this.socket = socket;
        this.transport = transport;
        this.peerAddress = peerAddress;
    }

    public static DtlsPskClient connect(InetAddress host, int port, byte[] psk) throws IOException {
        if (host == null || psk == null || psk.length != Protocol.PSK_LENGTH) {
            throw new IOException("Valid host and 256-bit PSK required");
        }
        DatagramSocket sock = null;
        try {
            sock = new DatagramSocket();
            sock.connect(host, port);
            UDPTransport udpTransport = new UDPTransport(sock, Protocol.DTLS_MTU);

            byte[] pskCopy = Arrays.copyOf(psk, psk.length);
            byte[] identity = Protocol.DTLS_PSK_IDENTITY.getBytes(StandardCharsets.UTF_8);
            BcTlsCrypto crypto = new BcTlsCrypto(new SecureRandom());
            BasicTlsPSKIdentity pskIdentity = new BasicTlsPSKIdentity(identity, pskCopy);

            PSKTlsClient tlsClient = new PSKTlsClient(crypto, pskIdentity) {
                @Override
                protected ProtocolVersion[] getSupportedVersions() {
                    return ProtocolVersion.DTLSv12.only();
                }

                @Override
                protected int[] getSupportedCipherSuites() {
                    return SUPPORTED_CIPHER_SUITES;
                }
            };

            DTLSClientProtocol protocol = new DTLSClientProtocol();
            DTLSTransport dtls = protocol.connect(tlsClient, udpTransport);
            return new DtlsPskClient(sock, dtls, host);
        } catch (IOException e) {
            if (sock != null) {
                try { sock.close(); } catch (Exception ignored) {}
            }
            throw e;
        } catch (RuntimeException e) {
            if (sock != null) {
                try { sock.close(); } catch (Exception ignored) {}
            }
            throw new IOException("DTLS-PSK handshake failed: " + e.getMessage(), e);
        }
    }

    public InetAddress getPeerAddress() {
        return peerAddress;
    }

    public boolean isClosed() {
        return closed.get() || socket.isClosed();
    }

    public void send(byte[] buf, int off, int len) throws IOException {
        if (closed.get()) {
            throw new IOException("DTLS session closed");
        }
        synchronized (sendLock) {
            if (closed.get()) {
                throw new IOException("DTLS session closed");
            }
            transport.send(buf, off, len);
        }
    }

    public int receive(byte[] buf, int off, int len, int waitMillis) throws IOException {
        if (closed.get()) {
            return -1;
        }
        return transport.receive(buf, off, len, waitMillis);
    }

    @Override
    public void close() {
        if (!closed.compareAndSet(false, true)) {
            return;
        }
        try {
            transport.close();
        } catch (Exception ignored) {}
        try {
            socket.close();
        } catch (Exception ignored) {}
    }
}
