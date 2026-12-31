package android.media;

public final class AudioFocusRequest {
    public final int gain;
    public final AudioManager.OnAudioFocusChangeListener listener;

    private AudioFocusRequest(Builder builder) {
        gain = builder.gain;
        listener = builder.listener;
    }

    public static final class Builder {
        private final int gain;
        private AudioManager.OnAudioFocusChangeListener listener;

        public Builder(int gain) { this.gain = gain; }
        public Builder setAudioAttributes(AudioAttributes attrs) { return this; }
        public Builder setAcceptsDelayedFocusGain(boolean enabled) { return this; }
        public Builder setOnAudioFocusChangeListener(AudioManager.OnAudioFocusChangeListener value) {
            listener = value;
            return this;
        }
        public AudioFocusRequest build() { return new AudioFocusRequest(this); }
    }
}
