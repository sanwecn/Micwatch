package android.view;

public class Surface {
    public boolean valid = false;

    public Surface() {}

    public Surface(boolean valid) {
        this.valid = valid;
    }

    public boolean isValid() { return valid; }
}
