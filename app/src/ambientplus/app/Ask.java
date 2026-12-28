// SPDX-License-Identifier: GPL-3.0-or-later
package ambientplus.app;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

/** A question over the page, looking like the rest of the app: a title, a line, perhaps a field, and up to three answers. */
final class Ask {
    private final Activity a;
    private final Dialog d;
    private final LinearLayout box, answers;
    private EditText field;

    Ask(Activity a, String title, String line) {
        this.a = a;
        d = new Dialog(a, Look.night ? android.R.style.Theme_Holo_Dialog_NoActionBar
                : android.R.style.Theme_Holo_Light_Dialog_NoActionBar);
        box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(Look.dp(24), Look.dp(20), Look.dp(24), Look.dp(24));
        box.setBackgroundDrawable(Look.box(Look.card, Look.outline, 1, 16));
        TextView t = Look.words(a, title, 20, Look.text);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        box.addView(t);
        if (line != null) box.addView(Look.words(a, line, 16, Look.text), Rows.wide(6));
        answers = new LinearLayout(a);
        answers.setBaselineAligned(false);
    }

    /** a field holding `text`, all of it selected, and the keyboard up */
    EditText field(String text) {
        field = new EditText(a);
        field.setSingleLine(true);
        field.setTextSize(18);
        field.setTextColor(Look.text);
        field.setBackgroundDrawable(Look.box(Look.background, Look.outline, 1, 10));
        field.setPadding(Look.dp(14), Look.dp(12), Look.dp(14), Look.dp(12));
        field.setText(text);
        field.selectAll();
        box.addView(field, Rows.wide(12));
        return field;
    }

    /** an answer; `then` may be null: the question just closes. The main one is filled */
    Ask answer(String label, boolean main, final Runnable then) {
        TextView b = Look.button(a, label, main);
        b.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                d.dismiss();
                if (then != null) then.run();
            }
        });
        answers.addView(b, Rows.share(52, answers.getChildCount() == 0 ? 0 : 10));
        return this;
    }

    /** a tap beside it doesn't close it: for what is shown only once */
    Ask staysOpen() {
        d.setCanceledOnTouchOutside(false);
        return this;
    }

    void show() {
        box.addView(answers, Rows.wide(20));
        d.setContentView(box);
        d.getWindow().setBackgroundDrawable(new ColorDrawable(0));
        if (field != null) d.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
        d.show();
        d.getWindow().setLayout(Look.dp(620), ViewGroup.LayoutParams.WRAP_CONTENT);
    }
}
