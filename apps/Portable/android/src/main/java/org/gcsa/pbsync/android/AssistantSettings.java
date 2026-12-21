package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.*;
import android.view.inputmethod.InputMethodManager;
import java.util.function.Consumer;

import static org.gcsa.pbsync.android.AssistantApi.*;
import static org.gcsa.pbsync.android.LibraryUi.*;

/** 齿轮编辑连接，输入栏只切换模型。列表加载仅属于本弹窗，关闭、改地址或改密钥都使旧结果失效。 */
final class AssistantSettings {
    private final MainActivity owner;
    private final LibraryUi ui;
    private final AutoCompleteTextView address;
    private final EditText key;
    private final TextView status, model;
    private final FrameLayout content;
    private ScrollView form;
    private AssistantModelPicker picker;
    private String modelId = "";
    private Provider provider;

    AssistantSettings(MainActivity owner, LibraryUi ui) {
        this.owner = owner;
        this.ui = ui;
        address = suggestions("API 地址");
        content = new FrameLayout(owner);
        model = ui.text("", 16, INK, false);
        ui.styleField(model);
        model.setGravity(android.view.Gravity.CENTER_VERTICAL);
        model.setCompoundDrawablesRelativeWithIntrinsicBounds(0, 0, R.drawable.vault_next, 0);
        model.setCompoundDrawablePadding(ui.dp(8));
        model.setFocusable(true);
        key = owner.input("API 密钥", "", true);
        status = ui.text("", 13, MUTED, false);
        status.setVisibility(View.GONE);
        status.setPadding(ui.dp(2), ui.dp(8), ui.dp(2), 0);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
    }

    private AutoCompleteTextView suggestions(String hint) {
        AutoCompleteTextView field = new AutoCompleteTextView(owner);
        field.setHint(hint);
        field.setSingleLine(true);
        field.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_VARIATION_URI);
        field.setTextSize(16);
        ui.styleField(field);
        field.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        field.setImeOptions(EditorInfo.IME_ACTION_NEXT | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        field.setDropDownHeight(ViewGroup.LayoutParams.WRAP_CONTENT);
        return field;
    }

    void show(Config initial, boolean switchOnly, AssistantStore store, Consumer<Config> saved) {
        LinearLayout fields = owner.fields();
        fields.setFocusableInTouchMode(true);
        provider = initial == null ? Provider.OPENAI : initial.provider();
        if (!switchOnly) {
            Spinner protocols = new Spinner(owner);
            protocols.setContentDescription("服务协议");
            protocols.setAdapter(new ArrayAdapter<>(owner, android.R.layout.simple_spinner_dropdown_item, Provider.values()));
            protocols.setSelection(provider.ordinal());
            protocols.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
                public void onNothingSelected(AdapterView<?> parent) {}
                public void onItemSelected(AdapterView<?> parent, View view, int position, long id) {
                    if (provider == Provider.values()[position]) return;
                    provider = Provider.values()[position];
                    configure(null);
                }
            });
            owner.addFieldLabel(fields, protocols, "服务协议");
            fields.addView(protocols, -1, ui.dp(48));
            owner.addField(fields, address, "API 地址");
            owner.addFieldLabel(fields, key, "API 密钥");
            fields.addView(ui.passwordRow(key, "API 密钥"));
        }
        configure(initial);
        address.addTextChangedListener(watch(() -> {
            // 端点更改后不能沿用上一个服务的认证材料，即使用户立刻点击获取列表。
            key.setText("");
            select("");
        }));
        key.addTextChangedListener(watch(() -> feedback("")));
        address.setOnClickListener(v -> address.showDropDown());
        // 返回表单或键盘跳转时不自动弹出地址建议，避免覆盖密钥与模型。
        address.setOnFocusChangeListener((v, focus) -> { if (!focus) address.dismissDropDown(); });
        owner.addFieldLabel(fields, model, "模型");
        fields.addView(model, new LinearLayout.LayoutParams(-1, -2));
        fields.addView(status);
        form = owner.scroll(fields);
        content.addView(form);
        AlertDialog dialog = new AlertDialog.Builder(owner).setTitle(switchOnly ? "切换模型" : "AI 模型与 API")
            .setView(content).setPositiveButton(switchOnly ? "切换" : "保存设置", null)
            .setNegativeButton("取消", null).create();
        if (switchOnly) choose(dialog, true);
        owner.protect(dialog, () -> {
            if (picker != null) picker.close();
            key.setText("");
        });
        model.setOnClickListener(v -> choose(dialog, false));
        dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setOnClickListener(v -> {
            if (!switchOnly && picker != null) returnToForm(dialog);
            else dialog.dismiss();
        });
        Button save = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        save.setOnClickListener(v -> {
            if (picker != null) {
                String choice = picker.choice();
                if (choice.isEmpty()) { feedback("请选择或输入模型"); return; }
                select(choice);
                if (!switchOnly) { returnToForm(dialog); return; }
            }
            Config config = value();
            try {
                okhttp3.HttpUrl endpoint = config.endpoint(false);
                if (!endpoint.isHttps() && !android.security.NetworkSecurityPolicy.getInstance()
                        .isCleartextTrafficPermitted(endpoint.host())) {
                    feedback("此版本仅支持 HTTPS 地址");
                    return;
                }
            }
            catch (java.io.IOException error) { feedback(error.getMessage()); return; }
            if (config.model().isEmpty()) { feedback("请选择或输入模型"); return; }
            if (owner.work(() -> { store.save(config); return config; }, result -> {
                dialog.dismiss();
                saved.accept(result);
            }, false, error -> {
                feedback("无法保存模型设置，请重试");
                save.setEnabled(true);
            })) save.setEnabled(false);
        });
    }

    /** 在同一受保护的窗口内切换内容，不叠加下拉窗口，也不嵌套两个滚动容器。 */
    private void choose(AlertDialog dialog, boolean switchOnly) {
        address.dismissDropDown();
        hideKeyboard();
        form.setVisibility(View.GONE);
        picker = new AssistantModelPicker(owner, ui, value());
        content.addView(picker, new FrameLayout.LayoutParams(-1, -2));
        picker.requestFocus();
        if (!switchOnly) {
            dialog.setTitle("选择模型");
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setText("确定");
            dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setText("返回");
        }
    }

    private void hideKeyboard() {
        if (content.isAttachedToWindow())
            owner.getSystemService(InputMethodManager.class).hideSoftInputFromWindow(content.getWindowToken(), 0);
    }

    private void returnToForm(AlertDialog dialog) {
        hideKeyboard();
        picker.close();
        content.removeView(picker);
        picker = null;
        form.setVisibility(View.VISIBLE);
        model.requestFocus();
        dialog.setTitle("AI 模型与 API");
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setText("保存设置");
        dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setText("取消");
    }

    private void select(String id) {
        modelId = id;
        model.setText(id.isEmpty() ? "选择或输入模型" : display(id));
        model.setTextColor(id.isEmpty() ? MUTED : INK);
        model.setContentDescription(id.isEmpty() ? "选择或输入模型" : "选择模型，" + display(id));
        status.setVisibility(View.GONE);
    }

    private void configure(Config initial) {
        // 正式清单禁止明文连接，只有允许回环访问的构建才建议本机 Ollama。
        boolean local = android.security.NetworkSecurityPolicy.getInstance().isCleartextTrafficPermitted("127.0.0.1");
        String[] urls = local ? provider.addresses : new String[]{provider.addresses[0]};
        address.setAdapter(new ArrayAdapter<>(owner, android.R.layout.simple_dropdown_item_1line, urls));
        address.setText(initial == null ? provider.addresses[0] : initial.address(), false);
        key.setText(initial == null ? "" : initial.key());
        select(initial == null ? "" : initial.model());
    }

    private Config value() {
        return new Config(provider, address.getText().toString().trim(), key.getText().toString().trim(),
            modelId);
    }

    private void feedback(String message) {
        if (picker != null) { picker.feedback(message); return; }
        status.setText(message);
        status.setVisibility(message.isEmpty() ? View.GONE : View.VISIBLE);
    }

    private static TextWatcher watch(Runnable changed) {
        return new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) {}
            public void afterTextChanged(Editable text) { changed.run(); }
        };
    }
}
