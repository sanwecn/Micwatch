package android.graphics.drawable;

import android.content.Context;
import android.os.Parcel;
import android.os.Parcelable;

public class Icon implements Parcelable {
    public final int resId;

    private Icon(int resId) {
        this.resId = resId;
    }

    public static Icon createWithResource(Context context, int resId) {
        return new Icon(resId);
    }

    @Override
    public int describeContents() {
        return 0;
    }

    @Override
    public void writeToParcel(Parcel dest, int flags) {
        dest.writeInt(resId);
    }
}
