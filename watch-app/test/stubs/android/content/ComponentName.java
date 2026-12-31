package android.content;

import android.os.Parcel;
import android.os.Parcelable;

public final class ComponentName implements Parcelable {
    private final String packageName;
    private final String className;

    public ComponentName(Context pkg, Class<?> cls) {
        this.packageName = (pkg != null) ? pkg.getPackageName() : "com.nomi.watchmic";
        this.className = (cls != null) ? cls.getName() : "";
    }

    public ComponentName(String pkg, String cls) {
        this.packageName = (pkg != null) ? pkg : "";
        this.className = (cls != null) ? cls : "";
    }

    public String getPackageName() {
        return packageName;
    }

    public String getClassName() {
        return className;
    }

    @Override
    public int describeContents() {
        return 0;
    }

    @Override
    public void writeToParcel(Parcel dest, int flags) {
        dest.writeString(packageName);
        dest.writeString(className);
    }
}
