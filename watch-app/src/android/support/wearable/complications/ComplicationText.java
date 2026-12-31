package android.support.wearable.complications;

import android.os.Bundle;
import android.os.Parcel;
import android.os.Parcelable;

/**
 * Minimal Wear OS ComplicationText Parcelable matching the
 * {@code android.support.wearable.complications.ComplicationText} wire format across
 * Wear OS 2, 3, and 4 without requiring external Gradle/Jetpack dependencies.
 */
public final class ComplicationText implements Parcelable {
    static final String KEY_SURROUNDING_STRING = "surrounding_string";

    private final CharSequence surroundingText;

    private ComplicationText(CharSequence surroundingText) {
        this.surroundingText = (surroundingText != null) ? surroundingText : "";
    }

    private ComplicationText(Parcel in) {
        Bundle bundle = in.readBundle(ComplicationText.class.getClassLoader());
        CharSequence text = (bundle != null) ? bundle.getCharSequence(KEY_SURROUNDING_STRING) : null;
        this.surroundingText = (text != null) ? text : "";
    }

    public static ComplicationText plainText(CharSequence text) {
        return new ComplicationText(text);
    }

    public CharSequence getText() {
        return surroundingText;
    }

    @Override
    public int describeContents() {
        return 0;
    }

    @Override
    public void writeToParcel(Parcel out, int flags) {
        Bundle bundle = new Bundle();
        bundle.putCharSequence(KEY_SURROUNDING_STRING, surroundingText);
        out.writeBundle(bundle);
    }

    public static final Creator<ComplicationText> CREATOR = new Creator<ComplicationText>() {
        @Override
        public ComplicationText createFromParcel(Parcel in) {
            return new ComplicationText(in);
        }

        @Override
        public ComplicationText[] newArray(int size) {
            return new ComplicationText[size];
        }
    };
}
