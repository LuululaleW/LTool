package imgui.il2cpp.tool;

import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;

/**
 * InputConnection jembatan keyboard lunak -> ImGui (mode demo/APK).
 *
 * Masalah yang dipecahkan (uji HP 30 Nov 14:28 WIB): keyboard tidak pernah
 * muncul saat mengetuk InputText, dan kalaupun muncul tidak ada jalan bagi
 * ketikan untuk sampai ke ImGui. Dua lapis hilang:
 *   (1) tidak ada InputConnection — Android tidak menganggap view ini
 *       editor teks, jadi IME tidak pernah dibuka;
 *   (2) tidak ada jembatan native — io.WantTextInput tidak pernah dibaca.
 * Lapis (2) ada di Main.cpp (SyncKeyboardWithImGui + JNI onTextInput /
 * onKeyEvent); kelas ini lapis (1) + pengiriman ketikan.
 *
 * Dipakai GlViewWrapper dan SurfaceViewWrapper lewat onCreateInputConnection.
 * BaseInputConnection menyediakan Editable dummy sendiri (view bukan
 * TextView), jadi commitText/setComposingText/deleteSurroundingText tetap
 * berjalan normal; override di sini hanya MENERUSKAN ke native.
 *
 * Catatan batasan: setComposingText diteruskan dengan cara hapus-lalu-ketik
 * (backspace sebanyak panjang komposisi lama, lalu ketik komposisi baru) —
 * cukup untuk Latin dan CJK sederhana; komposisi yang sangat panjang tetap
 * jalan, hanya lebih banyak event. Enter lewat performEditorAction.
 */
public class ImGuiInputConnection extends BaseInputConnection {

    private String lastComposing = "";

    public ImGuiInputConnection(View targetView) {
        super(targetView, true);
    }

    @Override
    public boolean commitText(CharSequence text, int newCursorPosition) {
        if (text != null && text.length() > 0) {
            lastComposing = "";
            NativeMethods.onTextInput(text.toString());
        }
        return super.commitText(text, newCursorPosition);
    }

    // J3 (SWEEP): tiap DEL dikirim DOWN + UP — seperti Enter di
    // performEditorAction. DOWN saja membuat Backspace "nyangkut"
    // (io.AddKeyEvent(key, true) tanpa pasangan false di native).
    private void sendDel(int keyCode) {
        NativeMethods.onKeyEvent(keyCode, KeyEvent.ACTION_DOWN, 0);
        NativeMethods.onKeyEvent(keyCode, KeyEvent.ACTION_UP, 0);
    }

    @Override
    public boolean setComposingText(CharSequence text, int newCursorPosition) {
        String s = text == null ? "" : text.toString();
        // Ganti span komposisi lama: hapus dulu, lalu ketik yang baru.
        for (int i = 0; i < lastComposing.length(); i++) {
            sendDel(KeyEvent.KEYCODE_DEL);
        }
        lastComposing = s;
        if (!s.isEmpty()) {
            NativeMethods.onTextInput(s);
        }
        return super.setComposingText(text, newCursorPosition);
    }

    @Override
    public boolean finishComposingText() {
        lastComposing = "";
        return super.finishComposingText();
    }

    // J10 (SWEEP): IME ditutup (mis. tombol BACK) — Android memanggil
    // closeConnection; beri tahu native supaya SyncKeyboardWithImGui
    // memanggil showSoftInput ulang bila InputText masih aktif.
    @Override
    public void closeConnection() {
        NativeMethods.onKeyboardClosed();
        super.closeConnection();
    }

    @Override
    public boolean deleteSurroundingText(int beforeLength, int afterLength) {
        for (int i = 0; i < beforeLength; i++) {
            sendDel(KeyEvent.KEYCODE_DEL);
        }
        for (int i = 0; i < afterLength; i++) {
            sendDel(KeyEvent.KEYCODE_FORWARD_DEL);
        }
        return super.deleteSurroundingText(beforeLength, afterLength);
    }

    @Override
    public boolean sendKeyEvent(KeyEvent event) {
        if (event == null) {
            return false;
        }
        if (NativeMethods.onKeyEvent(event.getKeyCode(), event.getAction(), event.getUnicodeChar())) {
            return true;
        }
        return super.sendKeyEvent(event);
    }

    @Override
    public boolean performEditorAction(int actionCode) {
        if (actionCode == EditorInfo.IME_ACTION_DONE
                || actionCode == EditorInfo.IME_ACTION_GO
                || actionCode == EditorInfo.IME_ACTION_SEARCH
                || actionCode == EditorInfo.IME_ACTION_SEND) {
            NativeMethods.onKeyEvent(KeyEvent.KEYCODE_ENTER, KeyEvent.ACTION_DOWN, 0);
            NativeMethods.onKeyEvent(KeyEvent.KEYCODE_ENTER, KeyEvent.ACTION_UP, 0);
            return true;
        }
        return super.performEditorAction(actionCode);
    }
}
