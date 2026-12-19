package org.gcsa.pbsync.android;

import android.view.View;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** 只在登录条目编辑器内生成密码，不碰剪贴板或持久化，最后仍由用户保存。 */
final class PasswordGenerator {
    private static final SecureRandom RANDOM = new SecureRandom();
    private static final String[] GROUPS = {
        "abcdefghijkmnopqrstuvwxyz", "ABCDEFGHJKLMNPQRSTUVWXYZ", "23456789", "!@#$%&*+-=?_"
    };

    /** 各启用字符集至少出现一次，打乱后避免固定位置泄露类型。 */
    static String generate(int length, boolean symbols) {
        if (length < 12 || length > 64) throw new IllegalArgumentException("长度超出范围");
        StringBuilder alphabet = new StringBuilder();
        List<Character> result = new ArrayList<>();
        for (int i = 0; i < (symbols ? 4 : 3); i++) {
            alphabet.append(GROUPS[i]);
            result.add(GROUPS[i].charAt(RANDOM.nextInt(GROUPS[i].length())));
        }
        while (result.size() < length) result.add(alphabet.charAt(RANDOM.nextInt(alphabet.length())));
        Collections.shuffle(result, RANDOM);
        StringBuilder password = new StringBuilder(length);
        for (char value : result) password.append(value);
        return password.toString();
    }

    static void attach(LibraryUi ui, LinearLayout form, EditText target) {
        LinearLayout panel = ui.column();
        panel.setVisibility(View.GONE);
        Button toggle = ui.button("密码生成器", false, () ->
            panel.setVisibility(panel.getVisibility() == View.GONE ? View.VISIBLE : View.GONE));
        form.addView(toggle);
        LinearLayout options = ui.row();
        SeekBar length = new SeekBar(form.getContext());
        length.setMin(12);
        length.setMax(64);
        length.setProgress(20);
        length.setContentDescription("密码长度");
        CheckBox symbols = new CheckBox(form.getContext());
        symbols.setText("符号");
        symbols.setChecked(true);
        options.addView(length, new LinearLayout.LayoutParams(0, ui.dp(48), 1));
        options.addView(symbols);
        panel.addView(options);
        Button fill = ui.button("生成并填入 20 位密码", true, () -> {
            target.setText(generate(length.getProgress(), symbols.isChecked()));
            target.setSelection(target.length());
        });
        length.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(SeekBar bar, int value, boolean user) {
                fill.setText("生成并填入 " + value + " 位密码");
            }
            public void onStartTrackingTouch(SeekBar bar) {}
            public void onStopTrackingTouch(SeekBar bar) {}
        });
        panel.addView(fill);
        form.addView(panel);
    }
}
