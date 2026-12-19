package org.gcsa.pbsync.android;

import android.view.View;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import java.security.SecureRandom;
import java.util.Arrays;

/** 本机随机生成密码。编辑器仅在明确填入时更改草稿，独立生成器不接触保险库。 */
final class PasswordGenerator {
    private static final SecureRandom RANDOM = new SecureRandom();
    static final int MIN_LENGTH = 8, MAX_LENGTH = 64, DEFAULT_LENGTH = 24;
    private static final String[] GROUPS = {
        "abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "0123456789", "!@#$%&*+-_=?.:"
    };
    static final int ALL_GROUPS = (1 << GROUPS.length) - 1;
    // 编辑器沿用排除易混字符的字母表和原有长度下限。
    private static final String[] EDITOR_GROUPS = {
        "abcdefghijkmnopqrstuvwxyz", "ABCDEFGHJKLMNPQRSTUVWXYZ", "23456789", "!@#$%&*+-=?_"
    };

    /** 字符组按小写、大写、数字、符号从低位到高位排列，与桌面端一致。 */
    static String generate(int length, int groups) {
        return generate(length, groups, GROUPS);
    }

    static String generate(int length, boolean symbols) {
        if (length < 12) throw new IllegalArgumentException("长度超出范围");
        return generate(length, symbols ? ALL_GROUPS : 0b0111, EDITOR_GROUPS);
    }

    /** 从所选字符的并集中均匀抽样，缺少任一组时整串重抽，避免固定位置或字符组偏好。 */
    private static String generate(int length, int groups, String[] sources) {
        if (length < MIN_LENGTH || length > MAX_LENGTH || groups == 0 || (groups & ~ALL_GROUPS) != 0)
            throw new IllegalArgumentException("请选择有效的密码长度和字符类型。");
        StringBuilder alphabet = new StringBuilder();
        int[] membership = new int[128];
        for (int i = 0; i < sources.length; i++) {
            if ((groups & (1 << i)) == 0) continue;
            alphabet.append(sources[i]);
            for (int j = 0; j < sources[i].length(); j++) membership[sources[i].charAt(j)] = 1 << i;
        }
        char[] result = new char[length];
        try {
            int present;
            do {
                present = 0;
                for (int i = 0; i < result.length; i++) {
                    char value = alphabet.charAt(RANDOM.nextInt(alphabet.length()));
                    result[i] = value;
                    present |= membership[value];
                }
            } while (present != groups);
            return new String(result);
        } finally { Arrays.fill(result, '\0'); }
    }

    static void attach(LibraryUi ui, LinearLayout form, EditText target) {
        LinearLayout panel = ui.column();
        panel.setVisibility(View.GONE);
        Button toggle = ui.button("密码生成器", false, () ->
            panel.setVisibility(panel.getVisibility() == View.GONE ? View.VISIBLE : View.GONE));
        toggle.setBackground(ui.ripple(0, 12, 0));
        LinearLayout.LayoutParams corner = new LinearLayout.LayoutParams(-2, ui.dp(48));
        corner.gravity = android.view.Gravity.END;
        form.addView(toggle, corner);
        panel.setBackground(ui.shape(LibraryUi.CANVAS, 16, 0));
        panel.setPadding(ui.dp(12), ui.dp(4), ui.dp(12), ui.dp(12));
        LinearLayout options = ui.row();
        SeekBar length = new SeekBar(form.getContext());
        length.setMin(12);
        length.setMax(MAX_LENGTH);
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
