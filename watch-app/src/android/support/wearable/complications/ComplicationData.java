package android.support.wearable.complications;

import android.app.PendingIntent;
import android.graphics.drawable.Icon;
import android.os.Bundle;
import android.os.Parcel;
import android.os.Parcelable;

/**
 * Minimal Wear OS ComplicationData Parcelable matching the
 * {@code android.support.wearable.complications.ComplicationData} wire format across
 * Wear OS 2, 3, and 4 without external Gradle/Jetpack dependencies.
 */
public final class ComplicationData implements Parcelable {
    public static final int TYPE_NOT_CONFIGURED = 1;
    public static final int TYPE_EMPTY = 2;
    public static final int TYPE_SHORT_TEXT = 3;
    public static final int TYPE_LONG_TEXT = 4;
    public static final int TYPE_RANGED_VALUE = 5;
    public static final int TYPE_LARGE_IMAGE = 6;
    public static final int TYPE_SMALL_IMAGE = 7;
    public static final int TYPE_ICON = 8;
    public static final int TYPE_NO_PERMISSION = 9;
    public static final int TYPE_NO_DATA = 10;

    public static final int IMAGE_STYLE_PHOTO = 1;
    public static final int IMAGE_STYLE_ICON = 2;

    static final String FIELD_SHORT_TEXT = "SHORT_TEXT";
    static final String FIELD_SHORT_TITLE = "SHORT_TITLE";
    static final String FIELD_LONG_TEXT = "LONG_TEXT";
    static final String FIELD_LONG_TITLE = "LONG_TITLE";
    static final String FIELD_ICON = "ICON";
    static final String FIELD_SMALL_IMAGE = "SMALL_IMAGE";
    static final String FIELD_IMAGE_STYLE = "IMAGE_STYLE";
    static final String FIELD_TAP_ACTION = "TAP_ACTION";
    static final String FIELD_CONTENT_DESCRIPTION = "CONTENT_DESCRIPTION";

    private final int type;
    private final Bundle fields;

    private ComplicationData(int type, Bundle fields) {
        this.type = type;
        this.fields = (fields != null) ? fields : new Bundle();
    }

    private ComplicationData(Parcel in) {
        this.type = in.readInt();
        Bundle readFields = in.readBundle(ComplicationData.class.getClassLoader());
        this.fields = (readFields != null) ? readFields : new Bundle();
    }

    public int getType() {
        return type;
    }

    @SuppressWarnings("deprecation")
    private <T extends Parcelable> T getParcelableField(String key) {
        return fields.getParcelable(key);
    }

    public ComplicationText getShortText() {
        return getParcelableField(FIELD_SHORT_TEXT);
    }

    public ComplicationText getShortTitle() {
        return getParcelableField(FIELD_SHORT_TITLE);
    }

    public ComplicationText getLongText() {
        return getParcelableField(FIELD_LONG_TEXT);
    }

    public ComplicationText getLongTitle() {
        return getParcelableField(FIELD_LONG_TITLE);
    }

    public Icon getIcon() {
        return getParcelableField(FIELD_ICON);
    }

    public Icon getSmallImage() {
        return getParcelableField(FIELD_SMALL_IMAGE);
    }

    public int getImageStyle() {
        return fields.getInt(FIELD_IMAGE_STYLE, 0);
    }

    public PendingIntent getTapAction() {
        return getParcelableField(FIELD_TAP_ACTION);
    }

    public ComplicationText getContentDescription() {
        return getParcelableField(FIELD_CONTENT_DESCRIPTION);
    }

    @Override
    public int describeContents() {
        return 0;
    }

    @Override
    public void writeToParcel(Parcel dest, int flags) {
        dest.writeInt(type);
        dest.writeBundle(fields);
    }

    public static final Creator<ComplicationData> CREATOR = new Creator<ComplicationData>() {
        @Override
        public ComplicationData createFromParcel(Parcel in) {
            return new ComplicationData(in);
        }

        @Override
        public ComplicationData[] newArray(int size) {
            return new ComplicationData[size];
        }
    };

    public static final class Builder {
        private final int type;
        private final Bundle fields = new Bundle();

        public Builder(int type) {
            this.type = type;
        }

        public Builder setShortText(ComplicationText shortText) {
            putParcelableOrRemove(FIELD_SHORT_TEXT, shortText);
            return this;
        }

        public Builder setShortTitle(ComplicationText shortTitle) {
            putParcelableOrRemove(FIELD_SHORT_TITLE, shortTitle);
            return this;
        }

        public Builder setLongText(ComplicationText longText) {
            putParcelableOrRemove(FIELD_LONG_TEXT, longText);
            return this;
        }

        public Builder setLongTitle(ComplicationText longTitle) {
            putParcelableOrRemove(FIELD_LONG_TITLE, longTitle);
            return this;
        }

        public Builder setIcon(Icon icon) {
            putParcelableOrRemove(FIELD_ICON, icon);
            return this;
        }

        public Builder setSmallImage(Icon smallImage) {
            putParcelableOrRemove(FIELD_SMALL_IMAGE, smallImage);
            return this;
        }

        public Builder setImageStyle(int imageStyle) {
            fields.putInt(FIELD_IMAGE_STYLE, imageStyle);
            return this;
        }

        public Builder setTapAction(PendingIntent tapAction) {
            putParcelableOrRemove(FIELD_TAP_ACTION, tapAction);
            return this;
        }

        public Builder setContentDescription(ComplicationText contentDescription) {
            putParcelableOrRemove(FIELD_CONTENT_DESCRIPTION, contentDescription);
            return this;
        }

        private void putParcelableOrRemove(String key, Parcelable value) {
            if (value == null) {
                fields.remove(key);
            } else {
                fields.putParcelable(key, value);
            }
        }

        public ComplicationData build() {
            return new ComplicationData(type, fields);
        }
    }
}
