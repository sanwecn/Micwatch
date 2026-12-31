package android.view.accessibility;

import java.util.ArrayList;
import java.util.List;

public class AccessibilityNodeInfo {
    public static final int ACTION_CLICK = 16;
    public static final int ACTION_LONG_CLICK = 32;

    public static final class AccessibilityAction {
        private final int id;
        private final CharSequence label;

        public AccessibilityAction(int actionId, CharSequence label) {
            this.id = actionId;
            this.label = label;
        }

        public int getId() { return id; }
        public CharSequence getLabel() { return label; }
    }

    private CharSequence contentDescription;
    private boolean clickable;
    private boolean longClickable;
    private final List<AccessibilityAction> actions = new ArrayList<>();

    public void setContentDescription(CharSequence desc) { this.contentDescription = desc; }
    public CharSequence getContentDescription() { return contentDescription; }

    public void setClickable(boolean clickable) { this.clickable = clickable; }
    public boolean isClickable() { return clickable; }

    public void setLongClickable(boolean longClickable) { this.longClickable = longClickable; }
    public boolean isLongClickable() { return longClickable; }

    public void addAction(AccessibilityAction action) {
        if (action != null) actions.add(action);
    }

    public List<AccessibilityAction> getActionList() {
        return actions;
    }
}
