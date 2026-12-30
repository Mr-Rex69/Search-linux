#include "passwords.h"

#include <libsecret/secret.h>
#include <errno.h>
#include <string.h>
#include <sys/random.h>


char *passwords_generate(gsize length, GError **error) {
    static const char alphabet[] =
        "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789!@#$%^&*()-_=+";
    const gsize alphabet_length = sizeof(alphabet) - 1;
    if (length < 12 || length > 128) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "Password length must be between 12 and 128 characters.");
        return NULL;
    }
    const guint limit = 256 - (256 % alphabet_length);
    char *password = g_malloc(length + 1);
    gsize written = 0;
    while (written < length) {
        guint8 bytes[64];
        ssize_t received = getrandom(bytes, sizeof(bytes), 0);
        if (received < 0) {
            if (errno == EINTR) continue;
            int saved_errno = errno;
            g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(saved_errno),
                        "Secure random generator failed: %s", g_strerror(saved_errno));
            g_free(password);
            return NULL;
        }
        for (ssize_t i = 0; i < received && written < length; i++) {
            if (bytes[i] >= limit) continue;
            password[written++] = alphabet[bytes[i] % alphabet_length];
        }
    }
    password[length] = '\0';
    return password;
}

static const SecretSchema browser_password_schema = {
    .name = "com.mrrex.SearchLinux.Password",
    .flags = SECRET_SCHEMA_NONE,
    .attributes = {
        [0] = { "origin", SECRET_SCHEMA_ATTRIBUTE_STRING },
        [1] = { "username", SECRET_SCHEMA_ATTRIBUTE_STRING }
    }
};

static const SecretSchema profile_password_schema = {
    .name = "com.mrrex.SearchLinux.ProfilePassword",
    .flags = SECRET_SCHEMA_NONE,
    .attributes = {
        [0] = { "profile", SECRET_SCHEMA_ATTRIBUTE_STRING },
        [1] = { "origin", SECRET_SCHEMA_ATTRIBUTE_STRING },
        [2] = { "username", SECRET_SCHEMA_ATTRIBUTE_STRING }
    }
};

gboolean passwords_delete_profile(const char *profile_name, GError **error) {
    if (!profile_name || !*profile_name ||
        g_str_equal(profile_name, "default")) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "The default profile credentials cannot be deleted this way.");
        return FALSE;
    }
    return secret_password_clear_sync(&profile_password_schema, NULL, error,
                                      "profile", profile_name, NULL);
}

/*
 * Move credentials only after every destination item has been stored. If any
 * item cannot be read or copied, the source entries are retained so a failed
 * profile rename never destroys the only copy of a saved password.
 */
gboolean passwords_rename_profile(const char *old_name, const char *new_name,
                                  GError **error) {
    if (!old_name || !*old_name || !new_name || !*new_name ||
        g_str_equal(old_name, "default") || g_str_equal(new_name, "default") ||
        g_str_equal(old_name, new_name)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "Invalid profile credential rename.");
        return FALSE;
    }

    GList *items = secret_password_search_sync(
        &profile_password_schema,
        SECRET_SEARCH_ALL | SECRET_SEARCH_LOAD_SECRETS,
        NULL, error, "profile", old_name, NULL);
    if (error && *error) return FALSE;
    if (!items) return TRUE;

    gboolean copied = TRUE;
    for (GList *node = items; node; node = node->next) {
        SecretRetrievable *item = SECRET_RETRIEVABLE(node->data);
        GHashTable *source_attributes = secret_retrievable_get_attributes(item);
        GHashTable *target_attributes = g_hash_table_new_full(
            g_str_hash, g_str_equal, g_free, g_free);
        GHashTableIter iter;
        gpointer key, value;
        g_hash_table_iter_init(&iter, source_attributes);
        while (g_hash_table_iter_next(&iter, &key, &value)) {
            g_hash_table_insert(target_attributes, g_strdup(key),
                                g_strdup(value));
        }
        g_hash_table_replace(target_attributes, g_strdup("profile"),
                             g_strdup(new_name));

        SecretValue *secret = secret_retrievable_retrieve_secret_sync(item,
                                                                       NULL,
                                                                       error);
        if (!secret) {
            copied = FALSE;
        } else {
            const char *label = secret_retrievable_get_label(item);
            copied = secret_password_storev_binary_sync(
                &profile_password_schema, target_attributes, NULL,
                label && *label ? label : "Search Linux saved login",
                secret, NULL, error);
            secret_value_unref(secret);
        }
        g_hash_table_unref(target_attributes);
        if (!copied) break;
    }

    g_list_free_full(items, g_object_unref);
    if (!copied) return FALSE;

    /*
     * Source entries are removed only after all destination writes succeed.
     * If cleanup fails, keep the rename successful: the destination already
     * contains every credential, while retaining an old duplicate is safer
     * than rolling the profile directory back and stranding the new copy.
     */
    GError *cleanup_error = NULL;
    gboolean cleared = secret_password_clear_sync(
        &profile_password_schema, NULL, &cleanup_error,
        "profile", old_name, NULL);
    if (!cleared || cleanup_error) {
        g_warning("Could not remove old profile credential entries after migration: %s",
                  cleanup_error ? cleanup_error->message : "no matching items removed");
        g_clear_error(&cleanup_error);
    }
    return TRUE;
}

typedef struct {
    GtkWidget *status;
    GtkWidget *password;
} PasswordOperation;

typedef struct {
    GtkWidget *window;
    GtkWidget *origin;
    GtkWidget *username;
    GtkWidget *password;
    GtkWidget *status;
    WebKitWebView *view;
    char *profile_name;
} PasswordDialog;

static PasswordOperation *operation_new(PasswordDialog *dialog) {
    PasswordOperation *operation = g_new0(PasswordOperation, 1);
    operation->status = g_object_ref(dialog->status);
    operation->password = g_object_ref(dialog->password);
    return operation;
}

static void operation_free(PasswordOperation *operation) {
    if (!operation) return;
    g_object_unref(operation->status);
    g_object_unref(operation->password);
    g_free(operation);
}

static void operation_status(PasswordOperation *operation, const char *message) {
    gtk_label_set_text(GTK_LABEL(operation->status), message);
}

static char *normalise_origin(const char *input, GError **error) {
    char *value = g_strdup(input ? input : "");
    g_strstrip(value);
    if (!*value) {
        g_set_error_literal(error, G_URI_ERROR, G_URI_ERROR_FAILED,
                            "Enter a website address first.");
        g_free(value);
        return NULL;
    }
    if (!strstr(value, "://")) {
        char *with_scheme = g_strconcat("https://", value, NULL);
        g_free(value);
        value = with_scheme;
    }
    GUri *uri = g_uri_parse(value, G_URI_FLAGS_NONE, error);
    g_free(value);
    if (!uri) return NULL;
    const char *scheme = g_uri_get_scheme(uri);
    const char *host = g_uri_get_host(uri);
    if (!scheme || !host ||
        (g_ascii_strcasecmp(scheme, "https") != 0 &&
         g_ascii_strcasecmp(scheme, "http") != 0)) {
        g_set_error_literal(error, G_URI_ERROR, G_URI_ERROR_BAD_SCHEME,
                            "Only HTTP and HTTPS website addresses are supported.");
        g_uri_unref(uri);
        return NULL;
    }
    int port = g_uri_get_port(uri);
    char *origin = port < 0
        ? g_strdup_printf("%s://%s", scheme, host)
        : g_strdup_printf("%s://%s:%d", scheme, host, port);
    g_uri_unref(uri);
    return origin;
}

static gboolean read_fields(PasswordDialog *dialog, char **origin,
                            char **username, gboolean require_password) {
    GError *error = NULL;
    *origin = normalise_origin(
        gtk_editable_get_text(GTK_EDITABLE(dialog->origin)), &error);
    if (!*origin) {
        gtk_label_set_text(GTK_LABEL(dialog->status),
                           error ? error->message : "Invalid website address.");
        g_clear_error(&error);
        return FALSE;
    }
    *username = g_strdup(gtk_editable_get_text(GTK_EDITABLE(dialog->username)));
    g_strstrip(*username);
    if (!**username) {
        gtk_label_set_text(GTK_LABEL(dialog->status), "Enter a username.");
        g_free(*origin);
        g_free(*username);
        *origin = NULL;
        *username = NULL;
        return FALSE;
    }
    if (require_password &&
        !*gtk_editable_get_text(GTK_EDITABLE(dialog->password))) {
        gtk_label_set_text(GTK_LABEL(dialog->status), "Enter a password to save.");
        g_free(*origin);
        g_free(*username);
        *origin = NULL;
        *username = NULL;
        return FALSE;
    }
    return TRUE;
}

static void store_finished(GObject *source, GAsyncResult *result,
                           gpointer user_data) {
    (void)source;
    PasswordOperation *operation = user_data;
    GError *error = NULL;
    if (secret_password_store_finish(result, &error))
        operation_status(operation, "Login saved in your system keyring.");
    else
        operation_status(operation, error ? error->message :
                         "Could not save this login.");
    g_clear_error(&error);
    operation_free(operation);
}

static void save_password(GtkButton *button, gpointer user_data) {
    (void)button;
    PasswordDialog *dialog = user_data;
    char *origin = NULL, *username = NULL;
    if (!read_fields(dialog, &origin, &username, TRUE)) return;
    const char *password =
        gtk_editable_get_text(GTK_EDITABLE(dialog->password));
    char *label = g_strdup_printf("Search Linux — %s (%s)", origin, username);
    PasswordOperation *operation = operation_new(dialog);
    operation_status(operation, "Saving to the system keyring…");
    if (g_strcmp0(dialog->profile_name, "default") == 0) {
        secret_password_store(&browser_password_schema, SECRET_COLLECTION_DEFAULT,
            label, password, NULL, store_finished, operation,
            "origin", origin, "username", username, NULL);
    } else {
        secret_password_store(&profile_password_schema, SECRET_COLLECTION_DEFAULT,
            label, password, NULL, store_finished, operation,
            "profile", dialog->profile_name, "origin", origin,
            "username", username, NULL);
    }
    g_free(label);
    g_free(origin);
    g_free(username);
}

static void lookup_finished(GObject *source, GAsyncResult *result,
                            gpointer user_data) {
    (void)source;
    PasswordOperation *operation = user_data;
    GError *error = NULL;
    char *password = secret_password_lookup_finish(result, &error);
    if (password) {
        gtk_editable_set_text(GTK_EDITABLE(operation->password), password);
        operation_status(operation, "Login retrieved from your system keyring.");
        secret_password_free(password);
    } else {
        operation_status(operation, error ? error->message :
                         "No saved login matched this website and username.");
    }
    g_clear_error(&error);
    operation_free(operation);
}

static void retrieve_password(GtkButton *button, gpointer user_data) {
    (void)button;
    PasswordDialog *dialog = user_data;
    char *origin = NULL, *username = NULL;
    if (!read_fields(dialog, &origin, &username, FALSE)) return;
    PasswordOperation *operation = operation_new(dialog);
    operation_status(operation, "Looking in the system keyring…");
    if (g_strcmp0(dialog->profile_name, "default") == 0) {
        secret_password_lookup(&browser_password_schema, NULL, lookup_finished,
            operation, "origin", origin, "username", username, NULL);
    } else {
        secret_password_lookup(&profile_password_schema, NULL, lookup_finished,
            operation, "profile", dialog->profile_name, "origin", origin,
            "username", username, NULL);
    }
    g_free(origin);
    g_free(username);
}

static void clear_finished(GObject *source, GAsyncResult *result,
                           gpointer user_data) {
    (void)source;
    PasswordOperation *operation = user_data;
    GError *error = NULL;
    gboolean removed = secret_password_clear_finish(result, &error);
    operation_status(operation, removed
        ? "Matching login removed from your system keyring."
        : (error ? error->message : "No matching login was removed."));
    g_clear_error(&error);
    operation_free(operation);
}

static void delete_password(GtkButton *button, gpointer user_data) {
    (void)button;
    PasswordDialog *dialog = user_data;
    char *origin = NULL, *username = NULL;
    if (!read_fields(dialog, &origin, &username, FALSE)) return;
    PasswordOperation *operation = operation_new(dialog);
    operation_status(operation, "Removing from the system keyring…");
    if (g_strcmp0(dialog->profile_name, "default") == 0) {
        secret_password_clear(&browser_password_schema, NULL, clear_finished,
            operation, "origin", origin, "username", username, NULL);
    } else {
        secret_password_clear(&profile_password_schema, NULL, clear_finished,
            operation, "profile", dialog->profile_name, "origin", origin,
            "username", username, NULL);
    }
    g_free(origin);
    g_free(username);
}



static void generate_password(GtkButton *button, gpointer user_data) {
    (void)button;
    PasswordDialog *dialog = user_data;
    GError *error = NULL;
    char *generated = passwords_generate(24, &error);
    if (!generated) {
        gtk_label_set_text(GTK_LABEL(dialog->status),
                           error ? error->message : "Could not generate a password.");
        g_clear_error(&error);
        return;
    }
    gtk_editable_set_text(GTK_EDITABLE(dialog->password), generated);
    gtk_label_set_text(GTK_LABEL(dialog->status),
                       "Generated a secure 24-character password. Save it to your keyring.");
    gsize generated_length = strlen(generated);
    volatile char *wipe = (volatile char *)generated;
    for (gsize i = 0; i < generated_length; i++) wipe[i] = 0;
    g_free(generated);
}

static void toggle_password_visibility(GtkButton *button, gpointer user_data) {
    PasswordDialog *dialog = user_data;
    gboolean visible = !gtk_entry_get_visibility(GTK_ENTRY(dialog->password));
    gtk_entry_set_visibility(GTK_ENTRY(dialog->password), visible);
    gtk_button_set_label(button, visible ? "Hide" : "Show");
}

static void fill_finished(GObject *object, GAsyncResult *result,
                          gpointer user_data) {
    PasswordOperation *operation = user_data;
    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(
        WEBKIT_WEB_VIEW(object), result, &error);
    gboolean filled = value && jsc_value_to_boolean(value);
    operation_status(operation, filled
        ? "Login fields filled. Review them before submitting."
        : (error ? error->message : "No visible login fields were found."));
    if (value) g_object_unref(value);
    g_clear_error(&error);
    operation_free(operation);
}

static void fill_page(GtkButton *button, gpointer user_data) {
    (void)button;
    PasswordDialog *dialog = user_data;
    const char *username = gtk_editable_get_text(GTK_EDITABLE(dialog->username));
    const char *password = gtk_editable_get_text(GTK_EDITABLE(dialog->password));
    if (!username || !*username || !password || !*password) {
        gtk_label_set_text(GTK_LABEL(dialog->status),
            "Retrieve a saved login or enter both fields first.");
        return;
    }
    if (!dialog->view) return;
    char *user64 = g_base64_encode((const guchar *)username, strlen(username));
    char *pass64 = g_base64_encode((const guchar *)password, strlen(password));
    char *script = g_strdup_printf(
        "(()=>{const d=s=>new TextDecoder().decode(Uint8Array.from(atob(s),c=>c.charCodeAt(0)));"
        "const u=d('%s'),p=d('%s'),v=e=>e&&!e.disabled&&e.offsetWidth>0&&e.offsetHeight>0;"
        "const pw=Array.from(document.querySelectorAll('input[type=password]')).find(v);"
        "if(!pw)return false;const f=pw.form||pw.closest('form')||document;"
        "const xs=Array.from(f.querySelectorAll('input:not([type]),input[type=text],input[type=email],input[autocomplete=username]'));"
        "const un=xs.find(v),set=Object.getOwnPropertyDescriptor(HTMLInputElement.prototype,'value').set;"
        "if(un){set.call(un,u);un.dispatchEvent(new Event('input',{bubbles:true}));un.dispatchEvent(new Event('change',{bubbles:true}));}"
        "set.call(pw,p);pw.dispatchEvent(new Event('input',{bubbles:true}));pw.dispatchEvent(new Event('change',{bubbles:true}));return true;})()",
        user64, pass64);
    PasswordOperation *operation = operation_new(dialog);
    operation_status(operation, "Filling login fields…");
    webkit_web_view_evaluate_javascript(dialog->view, script, -1, NULL, NULL,
        NULL, fill_finished, operation);
    g_free(script);
    g_free(user64);
    g_free(pass64);
}

static void password_dialog_free(gpointer data) {
    PasswordDialog *dialog = data;
    if (!dialog) return;
    if (dialog->view) g_object_remove_weak_pointer(G_OBJECT(dialog->view), (gpointer *)&dialog->view);
    g_free(dialog->profile_name);
    g_free(dialog);
}

void passwords_show(GtkWindow *parent, const char *initial_uri,
                    WebKitWebView *view, const char *profile_name) {
    PasswordDialog *dialog = g_new0(PasswordDialog, 1);
    dialog->view = view;
    if (view) g_object_add_weak_pointer(G_OBJECT(view), (gpointer *)&dialog->view);
    dialog->profile_name = g_strdup(profile_name ? profile_name : "default");
    dialog->window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog->window), "Password manager");
    gtk_window_set_default_size(GTK_WINDOW(dialog->window), 520, 300);
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(dialog->window), parent);
        gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog->window), TRUE);
    }

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 16);
    gtk_widget_set_margin_end(root, 16);
    gtk_widget_set_margin_top(root, 16);
    gtk_widget_set_margin_bottom(root, 16);
    gtk_window_set_child(GTK_WINDOW(dialog->window), root);

    GtkWidget *explanation = gtk_label_new(
        "Save and retrieve logins using your desktop's Secret Service keyring. "
        "Visible password forms are detected. Use Fill page after retrieving a login; credentials are never submitted automatically.");
    gtk_label_set_wrap(GTK_LABEL(explanation), TRUE);
    gtk_label_set_xalign(GTK_LABEL(explanation), 0.0f);
    gtk_box_append(GTK_BOX(root), explanation);

    dialog->origin = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(dialog->origin), "Website (https://example.com)");
    gtk_editable_set_text(GTK_EDITABLE(dialog->origin), initial_uri ? initial_uri : "");
    gtk_box_append(GTK_BOX(root), dialog->origin);

    dialog->username = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(dialog->username), "Username");
    gtk_box_append(GTK_BOX(root), dialog->username);

    dialog->password = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(dialog->password), FALSE);
    gtk_entry_set_input_purpose(GTK_ENTRY(dialog->password), GTK_INPUT_PURPOSE_PASSWORD);
    gtk_entry_set_placeholder_text(GTK_ENTRY(dialog->password), "Password");
    gtk_box_append(GTK_BOX(root), dialog->password);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *save = gtk_button_new_with_label("Save / Update");
    GtkWidget *retrieve = gtk_button_new_with_label("Retrieve");
    GtkWidget *remove = gtk_button_new_with_label("Delete");
    GtkWidget *fill = gtk_button_new_with_label("Fill page");
    GtkWidget *generate = gtk_button_new_with_label("Generate");
    GtkWidget *visibility = gtk_button_new_with_label("Show");
    gtk_box_append(GTK_BOX(actions), save);
    gtk_box_append(GTK_BOX(actions), retrieve);
    gtk_box_append(GTK_BOX(actions), remove);
    gtk_box_append(GTK_BOX(actions), fill);
    gtk_box_append(GTK_BOX(actions), generate);
    gtk_box_append(GTK_BOX(actions), visibility);
    gtk_box_append(GTK_BOX(root), actions);

    dialog->status = gtk_label_new(
        "Requires a Secret Service provider such as GNOME Keyring or KWallet.");
    gtk_label_set_wrap(GTK_LABEL(dialog->status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(dialog->status), 0.0f);
    gtk_box_append(GTK_BOX(root), dialog->status);

    g_signal_connect(save, "clicked", G_CALLBACK(save_password), dialog);
    g_signal_connect(retrieve, "clicked", G_CALLBACK(retrieve_password), dialog);
    g_signal_connect(remove, "clicked", G_CALLBACK(delete_password), dialog);
    g_signal_connect(fill, "clicked", G_CALLBACK(fill_page), dialog);
    g_signal_connect(generate, "clicked", G_CALLBACK(generate_password), dialog);
    g_signal_connect(visibility, "clicked",
                     G_CALLBACK(toggle_password_visibility), dialog);
    g_object_set_data_full(G_OBJECT(dialog->window), "password-dialog",
                            dialog, password_dialog_free);
    gtk_window_present(GTK_WINDOW(dialog->window));
}
