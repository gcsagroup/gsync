package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.*;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.Consumer;

import static org.gcsa.pbsync.android.AssistantApi.*;
import static org.gcsa.pbsync.android.LibraryUi.*;

/** 齿轮编辑连接，输入栏只切换模型。列表加载仅属于本弹窗，关闭、改地址或改密钥都使旧结果失效。 */
final class AssistantSettings {
    private final MainActivity owner;
    private final LibraryUi ui;
    private final AssistantApi api = new AssistantApi();
    private final ExecutorService queue = Executors.newSingleThreadExecutor();
    private final AutoCompleteTextView address, model;
    private final EditText key;
    private final TextView status;
    private Provider provider;
    private int revision;
    private boolean loading;

    AssistantSettings(MainActivity owner, LibraryUi ui) {
        this.owner = owner;
        this.ui = ui;
        address = suggestions("API 地址");
        model = suggestions("选择或输入模型");
        key = owner.input("API 密钥", "", true);
        status = ui.text("", 13, MUTED, false);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
    }

    private AutoCompleteTextView suggestions(String hint) {
        AutoCompleteTextView field = new AutoCompleteTextView(owner);
        field.setHint(hint);
        field.setSingleLine(true);
        field.setTextSize(15);
        field.setMinimumHeight(ui.dp(48));
        field.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        field.setImeOptions(EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        field.setDropDownHeight(ui.dp(180));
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
            fields.addView(ui.text("服务协议", 13, MUTED, true));
            fields.addView(protocols, -1, ui.dp(48));
            owner.addField(fields, address, "API 地址");
            fields.addView(ui.text("API 密钥", 13, MUTED, true));
            LinearLayout row = ui.row();
            row.addView(key, new LinearLayout.LayoutParams(0, -2, 1));
            row.addView(ui.new PasswordEye(key, "API 密钥"), ui.dp(48), ui.dp(48));
            fields.addView(row);
        }
        configure(initial);
        address.addTextChangedListener(watch(() -> {
            // 端点更改后不能沿用上一个服务的认证材料，即使用户立刻点击获取列表。
            key.setText("");
            model.setText("", false);
            invalidate();
        }));
        key.addTextChangedListener(watch(this::invalidate));
        address.setOnClickListener(v -> address.showDropDown());
        address.setOnFocusChangeListener((v, focus) -> { if (focus) address.showDropDown(); });
        owner.addField(fields, model, "模型");
        fields.addView(status);
        model.setOnClickListener(v -> load());
        model.setOnFocusChangeListener((v, focused) -> { if (focused) load(); });
        ScrollView scroll = new ScrollView(owner);
        scroll.addView(fields);
        AlertDialog dialog = new AlertDialog.Builder(owner).setTitle(switchOnly ? "切换模型" : "AI 模型与 API")
            .setView(scroll).setPositiveButton(switchOnly ? "切换" : "保存设置", null)
            .setNegativeButton("取消", null).create();
        owner.protect(dialog, () -> {
            queue.shutdownNow();
            invalidate();
            key.setText("");
        });
        Button save = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        save.setOnClickListener(v -> {
            Config config = value();
            try {
                okhttp3.HttpUrl endpoint = config.endpoint(false);
                if (!endpoint.isHttps() && !android.security.NetworkSecurityPolicy.getInstance()
                        .isCleartextTrafficPermitted(endpoint.host())) {
                    status.setText("此版本仅支持 HTTPS 地址");
                    return;
                }
            }
            catch (java.io.IOException error) { status.setText(error.getMessage()); return; }
            if (config.model().isEmpty()) { status.setText("请选择或输入模型"); return; }
            if (owner.work(() -> { store.save(config); return config; }, result -> {
                dialog.dismiss();
                saved.accept(result);
            }, false, error -> {
                status.setText("无法保存模型设置，请重试");
                save.setEnabled(true);
            })) save.setEnabled(false);
        });
        if (switchOnly) model.post(() -> {
            if (dialog.isShowing()) { model.requestFocus(); model.selectAll(); load(); }
        });
    }

    private void configure(Config initial) {
        // 正式清单禁止明文连接，只有允许回环访问的构建才建议本机 Ollama。
        boolean local = android.security.NetworkSecurityPolicy.getInstance().isCleartextTrafficPermitted("127.0.0.1");
        String[] urls = local ? provider.addresses : new String[]{provider.addresses[0]};
        address.setAdapter(new ArrayAdapter<>(owner, android.R.layout.simple_dropdown_item_1line, urls));
        address.setDropDownHeight(ViewGroup.LayoutParams.WRAP_CONTENT);
        address.setText(initial == null ? provider.addresses[0] : initial.address(), false);
        key.setText(initial == null ? "" : initial.key());
        model.setText(initial == null ? "" : initial.model(), false);
    }

    private Config value() {
        return new Config(provider, address.getText().toString().trim(), key.getText().toString().trim(),
            model.getText().toString().trim());
    }

    private void invalidate() {
        revision++;
        loading = false;
        api.cancel();
        model.dismissDropDown();
        model.setAdapter(null);
        status.setText("");
    }

    private void load() {
        if (queue.isShutdown() || loading) return;
        if (model.getAdapter() != null) { model.showDropDown(); return; }
        Config config = value();
        int token = ++revision;
        loading = true;
        status.setText("获取模型中…");
        queue.execute(() -> {
            try {
                List<String> names = api.models(config);
                owner.runOnUiThread(() -> {
                    if (revision != token) return;
                    loading = false;
                    status.setText(names.isEmpty() ? "暂无模型，可手动输入" : "");
                    if (names.isEmpty()) return;
                    Models adapter = new Models(names);
                    model.setAdapter(adapter);
                    if (model.hasFocus()) {
                        if (config.model().equals(value().model())) model.showDropDown();
                        else adapter.getFilter().filter(value().model(), model);
                    }
                });
            } catch (Exception error) {
                owner.runOnUiThread(() -> {
                    if (revision != token) return;
                    loading = false;
                    status.setText("无法获取模型，可手动输入");
                });
            }
        });
    }

    private final class Models extends ArrayAdapter<String> {
        private final List<String> all;
        Models(List<String> names) {
            super(owner, android.R.layout.simple_dropdown_item_1line, new ArrayList<>(names));
            all = names;
        }

        @Override public View getView(int index, View recycled, ViewGroup parent) {
            TextView label = (TextView)super.getView(index, recycled, parent);
            label.setText(display(getItem(index)));
            return label;
        }

        // 用原始 ID 提交，支持从中间输入版本号或界面上的可读名称。
        private final Filter filter = new Filter() {
            @Override protected FilterResults performFiltering(CharSequence constraint) {
                String query = constraint == null ? "" : constraint.toString().toLowerCase(Locale.ROOT);
                List<String> matches = new ArrayList<>();
                for (String id : all) {
                    if (id.toLowerCase(Locale.ROOT).contains(query)
                            || display(id).toLowerCase(Locale.ROOT).contains(query)) matches.add(id);
                }
                FilterResults result = new FilterResults();
                result.count = matches.size();
                result.values = matches;
                return result;
            }
            @Override @SuppressWarnings("unchecked")
            protected void publishResults(CharSequence constraint, FilterResults result) {
                setNotifyOnChange(false);
                clear();
                addAll((List<String>)result.values);
                notifyDataSetChanged();
            }
        };
        @Override public Filter getFilter() { return filter; }
    }

    private static TextWatcher watch(Runnable changed) {
        return new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) {}
            public void afterTextChanged(Editable text) { changed.run(); }
        };
    }
}
