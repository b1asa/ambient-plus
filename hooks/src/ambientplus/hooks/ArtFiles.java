package ambientplus.hooks;

import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;

/** Reading a cover named by path (plain Java, tested off the car). */
final class ArtFiles {
    private ArtFiles() {}

    /** the file's bytes if it's a regular file of min..max bytes, read whole; else null. Never throws. */
    static byte[] read(String path, int min, int max) {
        try {
            File f = new File(path);
            long n = f.length();
            if (!f.isFile() || n < min || n > max) return null;
            byte[] b = new byte[(int) n];
            InputStream in = new FileInputStream(f);
            try {
                int off = 0, k;
                while (off < b.length && (k = in.read(b, off, b.length - off)) > 0) off += k;
                return off == b.length ? b : null;
            } finally {
                in.close();
            }
        } catch (Throwable t) {
            return null;
        }
    }
}
