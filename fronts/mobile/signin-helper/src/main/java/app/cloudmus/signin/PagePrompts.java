package app.cloudmus.signin;

import android.app.Activity;
import android.app.AlertDialog;

import org.mozilla.geckoview.GeckoResult;
import org.mozilla.geckoview.GeckoSession;

import java.util.ArrayList;
import java.util.List;

// What a page asks of the browser itself: a <select>'s list, alert() and
// confirm(). GeckoView shows none of them on its own.
final class PagePrompts implements GeckoSession.PromptDelegate {
    private final Activity activity;

    PagePrompts(Activity activity) {
        this.activity = activity;
    }

    @Override
    public GeckoResult<PromptResponse> onChoicePrompt(GeckoSession from, ChoicePrompt prompt) {
        if (prompt.type == ChoicePrompt.Type.MULTIPLE)
            return null;
        List<ChoicePrompt.Choice> choices = new ArrayList<>();
        flatten(prompt.choices, choices);
        String[] labels = new String[choices.size()];
        int checked = -1;
        for (int i = 0; i < labels.length; ++i) {
            labels[i] = choices.get(i).label;
            if (choices.get(i).selected)
                checked = i;
        }
        GeckoResult<PromptResponse> result = new GeckoResult<>();
        new AlertDialog.Builder(activity)
                .setTitle(prompt.title)
                .setSingleChoiceItems(labels, checked, (dialog, which) -> {
                    result.complete(prompt.confirm(choices.get(which)));
                    dialog.dismiss();
                })
                .setOnCancelListener(dialog -> result.complete(prompt.dismiss()))
                .show();
        return result;
    }

    @Override
    public GeckoResult<PromptResponse> onAlertPrompt(GeckoSession from, AlertPrompt prompt) {
        GeckoResult<PromptResponse> result = new GeckoResult<>();
        new AlertDialog.Builder(activity)
                .setTitle(prompt.title)
                .setMessage(prompt.message)
                .setPositiveButton(android.R.string.ok, (dialog, which) -> result.complete(prompt.dismiss()))
                .setOnCancelListener(dialog -> result.complete(prompt.dismiss()))
                .show();
        return result;
    }

    @Override
    public GeckoResult<PromptResponse> onButtonPrompt(GeckoSession from, ButtonPrompt prompt) {
        GeckoResult<PromptResponse> result = new GeckoResult<>();
        new AlertDialog.Builder(activity)
                .setTitle(prompt.title)
                .setMessage(prompt.message)
                .setPositiveButton(android.R.string.ok,
                        (dialog, which) -> result.complete(prompt.confirm(ButtonPrompt.Type.POSITIVE)))
                .setNegativeButton(android.R.string.cancel,
                        (dialog, which) -> result.complete(prompt.confirm(ButtonPrompt.Type.NEGATIVE)))
                .setOnCancelListener(dialog -> result.complete(prompt.dismiss()))
                .show();
        return result;
    }

    // A list's groups, opened up: their items, the selectable ones.
    private void flatten(ChoicePrompt.Choice[] from, List<ChoicePrompt.Choice> into) {
        for (ChoicePrompt.Choice choice : from) {
            if (choice.items != null)
                flatten(choice.items, into);
            else if (!choice.disabled && !choice.separator)
                into.add(choice);
        }
    }
}
