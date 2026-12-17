#include <dos/dos.h>
#include <dos/dosextens.h>
#include <devices/inputevent.h>
#include <dos/dostags.h>
#include <json-c/json.h>
#include <libraries/mui.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/wb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "agent_internal.h"
#include "AmigaGPTConfig.h"
#include "ARexx.h"
#include "gui.h"
#include "openai.h"
#include "shellpath.h"

#define AGENT_COMMAND_FILE_FORMAT "T:amigagpt_agent_%lu.%s"
#define AGENT_DEFAULT_COMMAND_TIMEOUT 120
#define AGENT_COMMAND_POLL_TICKS 5
#define AGENT_MAX_FILE_BYTES (512UL * 1024UL)
#define AGENT_MAX_SEARCH_FILE_BYTES (256UL * 1024UL)
#define AGENT_MAX_INSTRUCTION_BYTES 16000
#define AGENT_MAX_HISTORY_BYTES (200UL * 1024UL)
#define AGENT_MAX_SEARCH_MATCHES 100
#define AGENT_MAX_SEARCH_DEPTH 8
#define AGENT_MAX_LIST_ENTRIES 500
#define AGENT_DEFAULT_READ_LINES 400

/**
 * What a tool can do to the system, which decides whether it needs approval
 **/
typedef enum {
    AGENT_TOOL_SAFE = 0,
    AGENT_TOOL_EDIT,
    AGENT_TOOL_EXECUTE
} AgentToolClass;

struct AgentToolDefinition {
    CONST_STRPTR name;
    AgentToolClass toolClass;
    CONST_STRPTR description;
    CONST_STRPTR schema;
};

static const struct AgentToolDefinition BUILT_IN_TOOLS[] = {
    {"shell", AGENT_TOOL_EXECUTE,
     "Run an AmigaDOS command in a Shell and return its exit code and output. "
     "The command runs in the project drawer when a project is active. Use "
     "AmigaDOS commands (list, type, copy, delete, makedir, rename), not "
     "Unix ones. Note that \"Assign NAME:\" alone removes that assign.",
     "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\","
     "\"description\":\"The AmigaDOS command line to run\"}},"
     "\"required\":[\"command\"]}"},
    {"read_file", AGENT_TOOL_SAFE,
     "Read a text file. Paths without a device name are relative to the "
     "project drawer. Long files are returned in parts: use offset and limit "
     "to read further.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
     "\"description\":\"The file to read, e.g. Work:Projects/main.c\"},"
     "\"offset\":{\"type\":\"integer\",\"description\":\"First line to "
     "return, starting at 1\"},\"limit\":{\"type\":\"integer\","
     "\"description\":\"Number of lines to return\"}},"
     "\"required\":[\"path\"]}"},
    {"write_file", AGENT_TOOL_EDIT,
     "Create a file or replace its whole contents. Missing drawers are "
     "created. Prefer edit_file for changing part of an existing file.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
     "\"description\":\"The file to write\"},\"content\":{\"type\":\"string\","
     "\"description\":\"The complete new contents\"}},"
     "\"required\":[\"path\",\"content\"]}"},
    {"edit_file", AGENT_TOOL_EDIT,
     "Replace an exact piece of text in a file. old_string must match the "
     "file exactly and must be unique unless replace_all is true.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
     "\"description\":\"The file to edit\"},\"old_string\":{\"type\":"
     "\"string\",\"description\":\"The exact text to replace\"},"
     "\"new_string\":{\"type\":\"string\",\"description\":\"The text to put "
     "in its place\"},\"replace_all\":{\"type\":\"boolean\","
     "\"description\":\"Replace every occurrence\"}},"
     "\"required\":[\"path\",\"old_string\",\"new_string\"]}"},
    {"list_directory", AGENT_TOOL_SAFE,
     "List the files and drawers in a drawer. Drawers end in a slash.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
     "\"description\":\"The drawer to list. Leave empty for the project "
     "drawer\"}},\"required\":[]}"},
    {"search_files", AGENT_TOOL_SAFE,
     "Search the text files below a drawer for a piece of text, ignoring "
     "case. Returns matching lines as path:line: text.",
     "{\"type\":\"object\",\"properties\":{\"pattern\":{\"type\":\"string\","
     "\"description\":\"The text to look for\"},\"path\":{\"type\":\"string\","
     "\"description\":\"The drawer to search. Leave empty for the project "
     "drawer\"}},\"required\":[\"pattern\"]}"},
    {"identify_file", AGENT_TOOL_SAFE,
     "Report the MIME type of a file from its contents.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
     "\"description\":\"The file to identify\"}},\"required\":[\"path\"]}"},
    {"fetch_url", AGENT_TOOL_EXECUTE,
     "Fetch a web address and return what it serves as text, for reading a "
     "page or calling a web API.",
     "{\"type\":\"object\",\"properties\":{\"url\":{\"type\":\"string\","
     "\"description\":\"An http:// or https:// address\"}},"
     "\"required\":[\"url\"]}"},
    {"download_file", AGENT_TOOL_EXECUTE,
     "Download a file from a web address and save it, for pictures, "
     "archives and other files that are not text.",
     "{\"type\":\"object\",\"properties\":{\"url\":{\"type\":\"string\","
     "\"description\":\"The http:// or https:// address of the file\"},\"path\":{"
     "\"type\":\"string\",\"description\":\"Where to save it. Leave it out "
     "to save it in the download drawer under the name in the address\"}},"
     "\"required\":[\"url\"]}"},
    {"run_installer", AGENT_TOOL_EXECUTE,
     "Install a package with its own installer, as the user would by "
     "double-clicking its Install icon. A package that comes with an "
     "installer must always be installed with this, never by copying its "
     "files.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
     "\"description\":\"The installer icon, without .info, or the drawer "
     "the package was unpacked in, to look for its installer there\"}},"
     "\"required\":[\"path\"]}"},
    {"generate_image", AGENT_TOOL_EXECUTE,
     "Generate a picture from a description with the user's image provider "
     "and save it as a file.",
     "{\"type\":\"object\",\"properties\":{\"prompt\":{\"type\":\"string\","
     "\"description\":\"What the picture should show\"},\"path\":{"
     "\"type\":\"string\",\"description\":\"Where to save it, ending in "
     ".png\"}},\"required\":[\"prompt\",\"path\"]}"},
    {"screenshot", AGENT_TOOL_EXECUTE,
     "Take a picture of the screen and look at it. Use this, with mouse and "
     "keyboard, only for what the shell, ARexx and file tools cannot do, "
     "such as operating a program that has no ARexx port. AmigaGPT hides its "
     "own window first so it is not in the way.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
     "\"description\":\"Optional file to save the picture to as a PNG\"}},"
     "\"required\":[]}"},
    {"mouse", AGENT_TOOL_EXECUTE,
     "Move the pointer and use a mouse button. Positions are in the pixels "
     "of the latest screenshot. Take a screenshot first to see where things "
     "are, and another afterwards to check what happened. Menus open with "
     "the right button: drag with button right from the screen's title bar "
     "to the menu item.",
     "{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\","
     "\"enum\":[\"move\",\"click\",\"double_click\",\"drag\"]},\"x\":{"
     "\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},\"button\":{"
     "\"type\":\"string\",\"enum\":[\"left\",\"right\",\"middle\"],"
     "\"description\":\"Default left\"},\"to_x\":{\"type\":\"integer\","
     "\"description\":\"Where a drag ends\"},\"to_y\":{\"type\":"
     "\"integer\"}},\"required\":[\"action\",\"x\",\"y\"]}"},
    {"keyboard", AGENT_TOOL_EXECUTE,
     "Type text or press a key in whichever window is active. Click a "
     "window or text field first to make it the one that receives keys. "
     "Amiga text fields insert at the cursor and a click may put it at the "
     "start, so to replace a field's text press right with shift (end of "
     "the text), then backspace with shift (deletes everything before the "
     "cursor), then type.",
     "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\","
     "\"description\":\"Text to type. A line break presses Return\"},"
     "\"key\":{\"type\":\"string\",\"description\":\"A key to press: a "
     "single character, or return, enter, escape, backspace, tab, delete, "
     "space, up, down, left, right, help, f1 to f10\"},\"qualifiers\":{"
     "\"type\":\"array\",\"items\":{\"type\":\"string\",\"enum\":["
     "\"shift\",\"ctrl\",\"alt\",\"lamiga\",\"ramiga\"]},"
     "\"description\":\"Keys held with key, e.g. ramiga with q\"},"
     "\"repeat\":{\"type\":\"integer\",\"description\":\"Times to press "
     "key\"}},\"required\":[]}"},
    {"host_command", AGENT_TOOL_EXECUTE,
     "Run a command in the shell of the host computer this Amiga is "
     "emulated on, and return its output. Use it only for what cannot be "
     "done, or is impractical, on the Amiga itself. The command uses the "
     "host's own syntax and paths, not AmigaDOS ones.",
     "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\","
     "\"description\":\"The host shell command line\"}},"
     "\"required\":[\"command\"]}"},
    {"list_arexx_ports", AGENT_TOOL_SAFE,
     "List the public message ports on this machine. Programs that can be "
     "scripted with ARexx appear here by their port name.",
     "{\"type\":\"object\",\"properties\":{},\"required\":[]}"},
    {"arexx", AGENT_TOOL_EXECUTE,
     "Send one ARexx command to the port of a running program and return RC "
     "and RESULT.",
     "{\"type\":\"object\",\"properties\":{\"port\":{\"type\":\"string\","
     "\"description\":\"The ARexx port name, e.g. MULTIVIEW.1\"},"
     "\"command\":{\"type\":\"string\",\"description\":\"The command to "
     "send\"}},\"required\":[\"port\",\"command\"]}"},
    {"load_skill", AGENT_TOOL_SAFE,
     "Load the instructions of one of the available skills. Do this before "
     "starting a task a skill covers, then follow what it says.",
     "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\","
     "\"description\":\"The name of the skill\"}},\"required\":[\"name\"]}"},
    {"run_subagent", AGENT_TOOL_SAFE,
     "Hand a self-contained task to a subagent, which works on it with its "
     "own fresh context and returns only its final report. The subagent "
     "knows nothing about this conversation, so the prompt must say "
     "everything it needs.",
     "{\"type\":\"object\",\"properties\":{\"agent\":{\"type\":\"string\","
     "\"description\":\"The name of the subagent, or general for a general "
     "purpose one\"},\"prompt\":{\"type\":\"string\",\"description\":\"The "
     "complete task\"}},\"required\":[\"agent\",\"prompt\"]}"},
    {NULL, AGENT_TOOL_SAFE, NULL, NULL}};

/**
 * Skills that are part of the program. They come first in the skill list,
 * so a skill on disk cannot take their name, and they cannot be edited or
 * deleted.
 **/
struct AgentBuiltInSkill {
    CONST_STRPTR name;
    CONST_STRPTR description;
    CONST_STRPTR body;
};

static const struct AgentBuiltInSkill BUILT_IN_SKILLS[] = {
    {"skill-creator",
     "Create a new skill or change an existing one. Use it whenever the user "
     "asks for a skill to be made, written, improved, fixed, renamed or "
     "deleted, or to turn a task you just did into a skill.",
     "# Skill creator\n"
     "\n"
     "A skill is a set of instructions for one kind of task. AmigaGPT finds "
     "skills by looking in the skills drawers, so a skill you write there is "
     "available at once: it can be loaded with load_skill straight away, "
     "appears in the user's Skills window and can be run as /<name>. There "
     "is no separate import step.\n"
     "\n"
     "## Where skills live\n"
     "\n"
     "- Skills for every project: " AGENT_GLOBAL_SKILLS_DIR "/<name>/SKILL.md\n"
     "- Skills for one project only: <project drawer>/.agents/skills/<name>/"
     "SKILL.md\n"
     "\n"
     "Put a new skill in " AGENT_GLOBAL_SKILLS_DIR " unless the user says it "
     "belongs to the active project only.\n"
     "\n"
     "## What a skill looks like\n"
     "\n"
     "A skill is a drawer named after the skill holding a file SKILL.md, "
     "which starts with a front matter block:\n"
     "\n"
     "---\n"
     "name: the-skill-name\n"
     "description: What the skill does and when to use it.\n"
     "---\n"
     "\n"
     "followed by the instructions.\n"
     "\n"
     "- name: lower case letters, digits and hyphens, at most 64 characters, "
     "the same as the drawer name. skill-creator is taken by this built-in "
     "skill.\n"
     "- description: one line of one or two sentences. An agent decides "
     "from the description alone whether to load the skill, so say what it "
     "does and name the tasks and words that should make an agent use it.\n"
     "- The instructions: clear numbered steps an agent can follow without "
     "guessing, with the exact AmigaDOS commands, ARexx commands, paths and "
     "settings it needs, what to check at the end and what to do when a "
     "step fails. Write for an agent that knows nothing about the task.\n"
     "- Keep SKILL.md short, a few hundred lines at most. Put long reference "
     "material, examples and scripts in further files in the same drawer "
     "(e.g. reference.md or scripts/backup.rexx), and say in SKILL.md what "
     "each file holds and when to read it.\n"
     "- Write every file in plain ISO 8859-1 text: no emoji, typographic "
     "quotes or long dashes, since other Amiga programs read these files.\n"
     "\n"
     "## Creating a skill\n"
     "\n"
     "1. Work out what the skill is for: the tasks it covers, the steps, the "
     "commands and the result. Take what you can from the request and from "
     "this conversation (a task you just carried out is a good basis). Ask "
     "the user only about what you cannot find out yourself.\n"
     "2. Pick a name and check with list_directory that "
     AGENT_GLOBAL_SKILLS_DIR " (or the project's .agents/skills drawer) has "
     "no drawer of that name yet. If it has, ask the user whether to change "
     "that skill instead.\n"
     "3. Write SKILL.md with write_file, which creates the drawers it needs, "
     "then any further files.\n"
     "4. Read SKILL.md back with load_skill to check the front matter was "
     "understood.\n"
     "5. Tell the user the name of the skill, where it is, and that it can "
     "be run as /<name>.\n"
     "\n"
     "When the user gives you a skill from somewhere else (a drawer, a "
     "SKILL.md file or a web address), copy it into the skills drawer: read "
     "or fetch_url it, then write it with write_file, keeping its name. A "
     "skill written for another agent can be used as it is, but change "
     "anything that only works on Unix or Windows into its AmigaDOS "
     "equivalent.\n"
     "\n"
     "## Changing a skill\n"
     "\n"
     "1. Load it with load_skill, which shows its drawer and its "
     "instructions, and read its other files if the change concerns them.\n"
     "2. Make focused changes with edit_file and keep the front matter "
     "intact. Rewrite the whole file with write_file only when most of it "
     "changes.\n"
     "3. To rename a skill, change its name: line and rename its drawer to "
     "match (with the shell command rename).\n"
     "4. Tell the user what you changed.\n"
     "\n"
     "## Deleting a skill\n"
     "\n"
     "Only when the user asks for it: delete its drawer with the shell "
     "command delete \"<drawer>\" ALL. Built-in skills such as this one "
     "cannot be changed or deleted. The user can also import, edit and "
     "delete skills in the Skills window of the Agent tab.\n"},
    {NULL, NULL, NULL}};

static struct json_object *settings = NULL;
static struct json_object *history = NULL;
/* The saved sessions, newest first: {"id","title","project","created",
 * "updated"} */
static struct json_object *sessionIndex = NULL;
/* The id of the current session, or "" while it has not been saved */
static UBYTE currentSessionId[32];
static ULONG sessionSerial = 0;
static struct json_object *skills = NULL;
static struct json_object *commands = NULL;
static struct json_object *subagents = NULL;
/* The instruction files and drawers already given to the model in this
 * session, as a set of lower case keys "f:<file>" and "d:<drawer>" */
static struct json_object *instructionsSeen = NULL;
static APTR requesterWindow = NULL;
static UBYTE effectiveModelBuffer[256];
static ULONG commandCounter = 0;
static BOOL agentRunning = FALSE;
static struct AgentDesktopHooks desktopHooks;
static BOOL desktopHidden = FALSE;
/* -1 until checked, then whether the host tools are installed and work */
static LONG hostToolsState = -1;
static UBYTE hostInfoText[512];
/* The picture made by the tool call that is running, for its result */
static STRPTR pendingImage = NULL;

static BOOL hostToolsAvailable(void);

/* ------------------------------------------------------------------------
 * Strings and files
 * ---------------------------------------------------------------------- */

void agentBufferAppendLength(struct AgentBuffer *buffer, CONST_STRPTR text,
                             ULONG length) {
    if (buffer == NULL || text == NULL || length == 0)
        return;
    if (buffer->length + length + 1 > buffer->capacity) {
        ULONG capacity = buffer->capacity > 0 ? buffer->capacity : 1024;
        STRPTR bigger;
        while (buffer->length + length + 1 > capacity)
            capacity *= 2;
        bigger = AllocVec(capacity, MEMF_ANY | MEMF_CLEAR);
        if (bigger == NULL)
            return;
        if (buffer->data != NULL) {
            CopyMem(buffer->data, bigger, buffer->length);
            FreeVec(buffer->data);
        }
        buffer->data = bigger;
        buffer->capacity = capacity;
    }
    CopyMem((APTR)text, buffer->data + buffer->length, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
}

void agentBufferAppend(struct AgentBuffer *buffer, CONST_STRPTR text) {
    if (text != NULL)
        agentBufferAppendLength(buffer, text, strlen(text));
}

void agentBufferFree(struct AgentBuffer *buffer) {
    if (buffer != NULL && buffer->data != NULL)
        FreeVec(buffer->data);
    if (buffer != NULL) {
        buffer->data = NULL;
        buffer->length = 0;
        buffer->capacity = 0;
    }
}

/* Hand over the text of a buffer, which is never NULL */
static STRPTR bufferTake(struct AgentBuffer *buffer) {
    STRPTR text = buffer->data;
    if (text == NULL)
        text = agentDuplicate("");
    buffer->data = NULL;
    buffer->length = 0;
    buffer->capacity = 0;
    return text;
}

STRPTR agentDuplicate(CONST_STRPTR text) {
    ULONG length;
    STRPTR copy;
    if (text == NULL)
        text = "";
    length = strlen(text);
    copy = AllocVec(length + 1, MEMF_ANY | MEMF_CLEAR);
    if (copy != NULL)
        CopyMem((APTR)text, copy, length);
    return copy;
}

STRPTR agentToLocal(CONST_STRPTR utf8) {
    STRPTR converted;
    STRPTR copy;
    if (utf8 == NULL)
        return NULL;
    if (utf8[0] == '\0')
        return agentDuplicate("");
    converted =
        CodesetsUTF8ToStr(CSA_DestCodeset, (Tag)systemCodeset, CSA_Source,
                          (Tag)utf8, CSA_MapForeignChars, TRUE, TAG_DONE);
    if (converted == NULL)
        return agentDuplicate(utf8);
    copy = agentDuplicate(converted);
    CodesetsFreeA(converted, NULL);
    return copy;
}

STRPTR agentToUtf8(CONST_STRPTR local) {
    UTF8 *converted;
    STRPTR copy;
    if (local == NULL)
        return NULL;
    if (local[0] == '\0')
        return agentDuplicate("");
    converted =
        CodesetsUTF8Create(CSA_SourceCodeset, (Tag)systemCodeset, CSA_Source,
                           (Tag)local, CSA_MapForeignChars, TRUE, TAG_DONE);
    if (converted == NULL)
        return agentDuplicate(local);
    copy = agentDuplicate((CONST_STRPTR)converted);
    CodesetsFreeA(converted, NULL);
    return copy;
}

static BOOL textIsUtf8(CONST_STRPTR text) {
    const UBYTE *p = (const UBYTE *)text;
    while (*p != '\0') {
        ULONG extra;
        if (*p < 0x80) {
            p++;
            continue;
        }
        if (*p >= 0xC2 && *p <= 0xDF)
            extra = 1;
        else if (*p >= 0xE0 && *p <= 0xEF)
            extra = 2;
        else if (*p >= 0xF0 && *p <= 0xF4)
            extra = 3;
        else
            return FALSE;
        p++;
        while (extra-- > 0) {
            if (*p < 0x80 || *p > 0xBF)
                return FALSE;
            p++;
        }
    }
    return TRUE;
}

STRPTR agentReadFile(CONST_STRPTR path, LONG *sizeOut) {
    BPTR file;
    LONG size;
    STRPTR data;

    if (sizeOut != NULL)
        *sizeOut = 0;
    if (path == NULL || path[0] == '\0')
        return NULL;
    file = Open(path, MODE_OLDFILE);
    if (file == 0)
        return NULL;
#if defined(__AMIGAOS4__)
    size = (LONG)GetFileSize(file);
#else
    Seek(file, 0, OFFSET_END);
    size = Seek(file, 0, OFFSET_BEGINNING);
#endif
    if (size < 0) {
        Close(file);
        return NULL;
    }
    data = AllocVec(size + 1, MEMF_ANY | MEMF_CLEAR);
    if (data == NULL) {
        Close(file);
        return NULL;
    }
    if (size > 0 && Read(file, data, size) != size) {
        Close(file);
        FreeVec(data);
        return NULL;
    }
    Close(file);
    data[size] = '\0';
    if (sizeOut != NULL)
        *sizeOut = size;
    return data;
}

BOOL agentWriteFile(CONST_STRPTR path, CONST_STRPTR data, ULONG length) {
    BPTR file;
    BOOL ok = TRUE;
    if (path == NULL || path[0] == '\0')
        return FALSE;
    file = Open(path, MODE_NEWFILE);
    if (file == 0)
        return FALSE;
    if (length > 0 && Write(file, (APTR)data, length) != (LONG)length)
        ok = FALSE;
    Close(file);
    return ok;
}

/* Read a text file as UTF-8, whichever of UTF-8 or the local character set
 * it was saved in */
static STRPTR readTextFileUtf8(CONST_STRPTR path) {
    LONG size = 0;
    STRPTR raw = agentReadFile(path, &size);
    STRPTR converted;
    if (raw == NULL)
        return NULL;
    if (textIsUtf8(raw))
        return raw;
    converted = agentToUtf8(raw);
    FreeVec(raw);
    return converted;
}

static BOOL pathExists(CONST_STRPTR path) {
    BPTR lock = Lock(path, SHARED_LOCK);
    if (lock == 0)
        return FALSE;
    UnLock(lock);
    return TRUE;
}

static void ensureDirectory(CONST_STRPTR path) {
    BPTR lock = Lock(path, SHARED_LOCK);
    if (lock == 0)
        lock = CreateDir(path);
    if (lock != 0)
        UnLock(lock);
}

/* Create every drawer leading up to a file */
static void ensureParentDirectories(CONST_STRPTR path) {
    UBYTE partial[AGENT_PATH_LENGTH];
    ULONG i;
    BOOL pastDevice = strchr(path, ':') == NULL;
    for (i = 0; path[i] != '\0' && i < sizeof(partial) - 1; i++) {
        if (path[i] == ':')
            pastDevice = TRUE;
        else if (path[i] == '/' && pastDevice && i > 0 && path[i - 1] != ':' &&
                 path[i - 1] != '/') {
            partial[i] = '\0';
            ensureDirectory(partial);
        }
        partial[i] = path[i];
    }
}

static void joinPath(STRPTR out, ULONG size, CONST_STRPTR directory,
                     CONST_STRPTR name) {
    strncpy(out, directory, size - 1);
    out[size - 1] = '\0';
    AddPart(out, name, size);
}

typedef void (*AgentDirectoryFunc)(CONST_STRPTR name, BOOL isDirectory,
                                   APTR userData);

static BOOL scanDirectory(CONST_STRPTR path, AgentDirectoryFunc func,
                          APTR userData) {
#if defined(__AMIGAOS4__)
    APTR context =
        ObtainDirContextTags(EX_StringNameInput, path, EX_DataFields,
                             EXF_NAME | EXF_TYPE, TAG_END);
    struct ExamineData *data;
    if (context == NULL)
        return FALSE;
    while ((data = ExamineDir(context)) != NULL)
        func(data->Name, EXD_IS_DIRECTORY(data) ? TRUE : FALSE, userData);
    ReleaseDirContext(context);
    return TRUE;
#else
    BPTR lock = Lock(path, SHARED_LOCK);
    struct FileInfoBlock *fib;
    BOOL ok = FALSE;
    if (lock == 0)
        return FALSE;
    fib = AllocDosObject(DOS_FIB, NULL);
    if (fib != NULL) {
        if (Examine(lock, fib) && fib->fib_DirEntryType > 0) {
            ok = TRUE;
            while (ExNext(lock, fib))
                func(fib->fib_FileName, fib->fib_DirEntryType > 0 ? TRUE : FALSE,
                     userData);
        }
        FreeDosObject(DOS_FIB, fib);
    }
    UnLock(lock);
    return ok;
#endif
}

static void deleteDiskObject(CONST_STRPTR path) {
#ifdef __AMIGAOS4__
    Delete(path);
#else
    DeleteFile(path);
#endif
}

static CONST_STRPTR jsonString(struct json_object *object, CONST_STRPTR key) {
    struct json_object *value;
    CONST_STRPTR text;
    if (object == NULL || !json_object_object_get_ex(object, key, &value))
        return "";
    if (!json_object_is_type(value, json_type_string))
        return "";
    text = json_object_get_string(value);
    return text != NULL ? text : "";
}

static void outputLocalKind(AgentOutputFunc output, AgentOutputKind kind,
                            CONST_STRPTR localText) {
    STRPTR utf8;
    if (output == NULL || localText == NULL || localText[0] == '\0')
        return;
    utf8 = agentToUtf8(localText);
    if (utf8 != NULL) {
        output(kind, utf8);
        FreeVec(utf8);
    }
}

static void outputLocal(AgentOutputFunc output, CONST_STRPTR localText) {
    outputLocalKind(output, AGENT_OUTPUT_INFO, localText);
}

/* Cut a tool result that would fill the model's context */
static STRPTR limitToolOutput(STRPTR text) {
    ULONG length;
    ULONG cut = AGENT_TOOL_OUTPUT_MAX;
    struct AgentBuffer buffer = {NULL, 0, 0};
    UBYTE note[96];
    if (text == NULL)
        return agentDuplicate("");
    length = strlen(text);
    if (length <= AGENT_TOOL_OUTPUT_MAX)
        return text;
    while (cut > 0 && ((UBYTE)text[cut] & 0xC0) == 0x80)
        cut--;
    agentBufferAppendLength(&buffer, text, cut);
    snprintf(note, sizeof(note), "\n[Output truncated: %lu of %lu bytes shown]",
             cut, length);
    agentBufferAppend(&buffer, note);
    FreeVec(text);
    return bufferTake(&buffer);
}

/* ------------------------------------------------------------------------
 * Settings and projects
 * ---------------------------------------------------------------------- */

static void saveSession(void);

static void saveSettings(void) {
    CONST_STRPTR text;
    if (settings == NULL)
        return;
    text = json_object_to_json_string_ext(settings, JSON_C_TO_STRING_PRETTY);
    if (text != NULL)
        agentWriteFile(AGENT_SETTINGS_PATH, text, strlen(text));
}

static LONG settingsGetInt(CONST_STRPTR key, LONG defaultValue) {
    struct json_object *value;
    if (settings == NULL || !json_object_object_get_ex(settings, key, &value))
        return defaultValue;
    return (LONG)json_object_get_int(value);
}

static void settingsSetInt(CONST_STRPTR key, LONG value) {
    if (settings == NULL)
        return;
    json_object_object_add(settings, key, json_object_new_int(value));
    saveSettings();
}

static struct json_object *projectsArray(void) {
    struct json_object *projects;
    if (settings == NULL)
        return NULL;
    if (!json_object_object_get_ex(settings, "projects", &projects) ||
        !json_object_is_type(projects, json_type_array)) {
        projects = json_object_new_array();
        json_object_object_add(settings, "projects", projects);
    }
    return projects;
}

static struct json_object *activeProjectObject(void) {
    LONG index = agentGetActiveProject();
    if (index < 0)
        return NULL;
    return json_object_array_get_idx(projectsArray(), index);
}

/* The drawer of the active project in the local character set, or "" */
static CONST_STRPTR activeProjectPath(void) {
    return jsonString(activeProjectObject(), "path");
}

void agentSetRequesterWindow(APTR windowObject) {
    requesterWindow = windowObject;
}

void agentSetDesktopHooks(const struct AgentDesktopHooks *hooks) {
    if (hooks != NULL)
        desktopHooks = *hooks;
    else
        memset(&desktopHooks, 0, sizeof(desktopHooks));
}

/* Get this program's windows out of the way before the desktop is looked
 * at or operated, and show the control window instead */
static void hideForDesktop(void) {
    if (desktopHidden || desktopHooks.begin == NULL)
        return;
    desktopHooks.begin();
    desktopHidden = TRUE;
    /* Let the screen redraw what was underneath */
    Delay(40);
}

static void showAfterDesktop(void) {
    if (!desktopHidden || desktopHooks.end == NULL)
        return;
    desktopHooks.end();
    desktopHidden = FALSE;
}

/* Tell the control window what the agent is doing */
static void desktopActivity(CONST_STRPTR text) {
    if (desktopHooks.activity != NULL && text != NULL && text[0] != '\0')
        desktopHooks.activity(text);
}

static struct Window *desktopControlWindow(void) {
    return desktopHidden && desktopHooks.controlWindow != NULL
               ? desktopHooks.controlWindow()
               : NULL;
}

static AgentInputState desktopBeforeInput(BOOL keyboard) {
    if (desktopHooks.beforeInput == NULL)
        return isRequestCancelled() ? AGENT_INPUT_STOPPED : AGENT_INPUT_GO;
    return desktopHooks.beforeInput(keyboard);
}

static void desktopAfterInput(void) {
    if (desktopHooks.afterInput != NULL)
        desktopHooks.afterInput();
}

/* What the user wrote in the control window while the agent worked, UTF-8,
 * or NULL. Free it with FreeVec() */
static STRPTR takeUserMessage(void) {
    STRPTR message;
    if (desktopHooks.takeMessage == NULL)
        return NULL;
    message = desktopHooks.takeMessage();
    if (message != NULL && message[0] == '\0') {
        FreeVec(message);
        message = NULL;
    }
    return message;
}

static STRPTR inputRefused(AgentInputState state, BOOL *isError) {
    *isError = TRUE;
    if (state == AGENT_INPUT_NO_FOCUS)
        return agentDuplicate(
            "Error: no window has the input focus, so the keys would go to "
            "AmigaGPT's control window. Click the window you want to type "
            "into first, then try again.");
    return agentDuplicate("The user stopped the agent.");
}

AgentApprovalMode agentGetApprovalMode(void) {
    LONG mode = settingsGetInt("approvalMode", AGENT_APPROVAL_ASK);
    if (mode < 0 || mode >= AGENT_APPROVAL_COUNT)
        mode = AGENT_APPROVAL_ASK;
    return (AgentApprovalMode)mode;
}

void agentSetApprovalMode(AgentApprovalMode mode) {
    settingsSetInt("approvalMode", (LONG)mode);
}

AgentEffort agentGetEffort(void) {
    LONG effort = settingsGetInt("effort", AGENT_EFFORT_DEFAULT);
    if (effort < 0 || effort >= AGENT_EFFORT_COUNT)
        effort = AGENT_EFFORT_DEFAULT;
    return (AgentEffort)effort;
}

void agentSetEffort(AgentEffort effort) {
    settingsSetInt("effort", (LONG)effort);
}

CONST_STRPTR agentGetModel(void) { return jsonString(settings, "model"); }

void agentSetModel(CONST_STRPTR model) {
    if (settings == NULL)
        return;
    json_object_object_add(settings, "model",
                           json_object_new_string(model != NULL ? model : ""));
    saveSettings();
}

AgentInstallerMode agentGetInstallerMode(void) {
    LONG mode = settingsGetInt("installerMode", AGENT_INSTALLER_USER);
    if (mode < 0 || mode >= AGENT_INSTALLER_COUNT)
        mode = AGENT_INSTALLER_USER;
    return (AgentInstallerMode)mode;
}

void agentSetInstallerMode(AgentInstallerMode mode) {
    settingsSetInt("installerMode", (LONG)mode);
}

BOOL agentGetPreferHostTools(void) {
    return settingsGetInt("preferHostTools", 1) != 0 ? TRUE : FALSE;
}

void agentSetPreferHostTools(BOOL prefer) {
    settingsSetInt("preferHostTools", prefer ? 1 : 0);
}

static void settingsSetString(CONST_STRPTR key, CONST_STRPTR value) {
    if (settings == NULL)
        return;
    json_object_object_add(settings, key,
                           json_object_new_string(value != NULL ? value : ""));
    saveSettings();
}

CONST_STRPTR agentGetDownloadDrawer(void) {
    return jsonString(settings, "downloadDrawer");
}

void agentSetDownloadDrawer(CONST_STRPTR drawer) {
    settingsSetString("downloadDrawer", drawer);
}

CONST_STRPTR agentGetInstallDrawer(void) {
    return jsonString(settings, "installDrawer");
}

void agentSetInstallDrawer(CONST_STRPTR drawer) {
    settingsSetString("installDrawer", drawer);
}

CONST_STRPTR agentEffectiveModel(void) {
    CONST_STRPTR model = agentGetModel();
    if (model[0] == '\0') {
        struct ChatRequestSettings chatSettings;
        configGetActiveChatRequestSettings(&chatSettings);
        model = chatSettings.model != NULL ? chatSettings.model : "";
    }
    strncpy(effectiveModelBuffer, model, sizeof(effectiveModelBuffer) - 1);
    effectiveModelBuffer[sizeof(effectiveModelBuffer) - 1] = '\0';
    return effectiveModelBuffer;
}

ULONG agentProjectCount(void) {
    struct json_object *projects = projectsArray();
    return projects != NULL ? (ULONG)json_object_array_length(projects) : 0;
}

CONST_STRPTR agentProjectName(ULONG index) {
    return jsonString(json_object_array_get_idx(projectsArray(), index),
                      "name");
}

CONST_STRPTR agentProjectPath(ULONG index) {
    return jsonString(json_object_array_get_idx(projectsArray(), index),
                      "path");
}

LONG agentGetActiveProject(void) {
    CONST_STRPTR active = jsonString(settings, "activeProject");
    ULONG count = agentProjectCount();
    ULONG i;
    if (active[0] == '\0')
        return -1;
    for (i = 0; i < count; i++) {
        if (strcmp(agentProjectName(i), active) == 0)
            return (LONG)i;
    }
    return -1;
}

void agentSetActiveProject(LONG index) {
    if (settings == NULL)
        return;
    if (index < 0 || (ULONG)index >= agentProjectCount())
        index = -1;
    /* A session belongs to one project */
    if (index != agentGetActiveProject() && history != NULL &&
        json_object_array_length(history) > 0)
        agentNewSession();
    json_object_object_add(
        settings, "activeProject",
        json_object_new_string(index >= 0 ? agentProjectName((ULONG)index)
                                          : ""));
    saveSettings();
}

LONG agentAddProject(CONST_STRPTR path) {
    struct json_object *projects = projectsArray();
    struct json_object *project;
    UBYTE name[108];
    UBYTE candidate[120];
    CONST_STRPTR part;
    ULONG count = agentProjectCount();
    ULONG suffix = 2;
    ULONG i;
    BOOL taken;

    if (projects == NULL || path == NULL || path[0] == '\0')
        return -1;
    for (i = 0; i < count; i++) {
        if (strcasecmp(agentProjectPath(i), path) == 0) {
            agentSetActiveProject((LONG)i);
            return (LONG)i;
        }
    }

    /* Name the project after its drawer, or its volume for a root drawer */
    part = FilePart(path);
    strncpy(name, part != NULL && part[0] != '\0' ? part : path,
            sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    if (name[0] != '\0' && name[strlen(name) - 1] == ':')
        name[strlen(name) - 1] = '\0';
    strncpy(candidate, name, sizeof(candidate) - 1);
    candidate[sizeof(candidate) - 1] = '\0';
    do {
        taken = FALSE;
        for (i = 0; i < count; i++) {
            if (strcasecmp(agentProjectName(i), candidate) == 0) {
                taken = TRUE;
                snprintf(candidate, sizeof(candidate), "%s %lu", name,
                         suffix++);
                break;
            }
        }
    } while (taken);

    project = json_object_new_object();
    json_object_object_add(project, "name", json_object_new_string(candidate));
    json_object_object_add(project, "path", json_object_new_string(path));
    json_object_object_add(project, "allow", json_object_new_array());
    json_object_array_add(projects, project);
    agentSetActiveProject((LONG)count);
    return (LONG)count;
}

void agentRemoveProject(ULONG index) {
    struct json_object *projects = projectsArray();
    LONG active = agentGetActiveProject();
    if (projects == NULL || index >= agentProjectCount())
        return;
    if (active == (LONG)index)
        agentSetActiveProject(-1);
    json_object_array_del_idx(projects, index, 1);
    saveSettings();
}

void agentInstructionsPath(STRPTR buffer, ULONG size) {
    CONST_STRPTR project = activeProjectPath();
    if (project[0] != '\0')
        joinPath(buffer, size, project, "AGENTS.md");
    else {
        strncpy(buffer, AGENT_GLOBAL_INSTRUCTIONS_PATH, size - 1);
        buffer[size - 1] = '\0';
    }
    if (!pathExists(buffer))
        agentWriteFile(buffer, "", 0);
}

void agentMcpConfigPath(STRPTR buffer, ULONG size) {
    static CONST_STRPTR emptyConfig = "{\n  \"mcpServers\": {\n  }\n}\n";
    CONST_STRPTR project = activeProjectPath();
    if (project[0] != '\0') {
        UBYTE directory[AGENT_PATH_LENGTH];
        joinPath(directory, sizeof(directory), project, ".agents");
        ensureDirectory(directory);
        joinPath(buffer, size, directory, "mcp.json");
    } else {
        strncpy(buffer, AGENT_GLOBAL_MCP_PATH, size - 1);
        buffer[size - 1] = '\0';
    }
    if (!pathExists(buffer))
        agentWriteFile(buffer, emptyConfig, strlen(emptyConfig));
}

/* ------------------------------------------------------------------------
 * Skills, commands and subagents
 * ---------------------------------------------------------------------- */

/* The text after the front matter block, or the whole text without one */
static CONST_STRPTR frontMatterBody(CONST_STRPTR text) {
    CONST_STRPTR p = text;
    if (strncmp(p, "---", 3) != 0)
        return text;
    p = strchr(p, '\n');
    while (p != NULL) {
        p++;
        if (strncmp(p, "---", 3) == 0) {
            p = strchr(p, '\n');
            return p != NULL ? p + 1 : text + strlen(text);
        }
        p = strchr(p, '\n');
    }
    return text;
}

/* Read "key: value" from the front matter block at the top of a file */
static BOOL frontMatterValue(CONST_STRPTR text, CONST_STRPTR key, STRPTR out,
                             ULONG size) {
    CONST_STRPTR body = frontMatterBody(text);
    CONST_STRPTR line = text;
    ULONG keyLength = strlen(key);
    out[0] = '\0';
    if (body == text)
        return FALSE;
    while (line != NULL && line < body) {
        if (strncmp(line, key, keyLength) == 0 && line[keyLength] == ':') {
            CONST_STRPTR value = line + keyLength + 1;
            ULONG i = 0;
            while (*value == ' ' || *value == '\t')
                value++;
            if (*value == '"' || *value == '\'')
                value++;
            while (value[i] != '\0' && value[i] != '\n' && value[i] != '\r' &&
                   i + 1 < size) {
                out[i] = value[i];
                i++;
            }
            while (i > 0 && (out[i - 1] == '"' || out[i - 1] == '\'' ||
                             out[i - 1] == ' '))
                i--;
            out[i] = '\0';
            return i > 0;
        }
        line = strchr(line, '\n');
        if (line != NULL)
            line++;
    }
    return FALSE;
}

static struct json_object *findByName(struct json_object *array,
                                      CONST_STRPTR name) {
    ULONG count;
    ULONG i;
    if (array == NULL || name == NULL)
        return NULL;
    count = (ULONG)json_object_array_length(array);
    for (i = 0; i < count; i++) {
        struct json_object *entry = json_object_array_get_idx(array, i);
        if (strcasecmp(jsonString(entry, "name"), name) == 0)
            return entry;
    }
    return NULL;
}

struct CatalogScan {
    CONST_STRPTR directory;
    struct json_object *array;
    BOOL skillDirectories;
    /* "global" or "project" */
    CONST_STRPTR scope;
};

static void catalogEntryFound(CONST_STRPTR name, BOOL isDirectory,
                              APTR userData) {
    struct CatalogScan *scan = (struct CatalogScan *)userData;
    UBYTE path[AGENT_PATH_LENGTH];
    UBYTE file[AGENT_PATH_LENGTH];
    UBYTE entryName[128];
    UBYTE description[512];
    UBYTE value[256];
    STRPTR text;
    STRPTR nameUtf8;
    struct json_object *entry;

    joinPath(path, sizeof(path), scan->directory, name);
    if (scan->skillDirectories) {
        if (!isDirectory)
            return;
        joinPath(file, sizeof(file), path, "SKILL.md");
        strncpy(entryName, name, sizeof(entryName) - 1);
        entryName[sizeof(entryName) - 1] = '\0';
    } else {
        ULONG length = strlen(name);
        if (isDirectory || length < 4 || strcasecmp(name + length - 3, ".md") != 0)
            return;
        strncpy(file, path, sizeof(file) - 1);
        file[sizeof(file) - 1] = '\0';
        strncpy(entryName, name, sizeof(entryName) - 1);
        entryName[sizeof(entryName) - 1] = '\0';
        if (length - 3 < sizeof(entryName))
            entryName[length - 3] = '\0';
    }

    text = readTextFileUtf8(file);
    if (text == NULL)
        return;
    nameUtf8 = agentToUtf8(entryName);
    if (frontMatterValue(text, "name", value, sizeof(value))) {
        if (nameUtf8 != NULL)
            FreeVec(nameUtf8);
        nameUtf8 = agentDuplicate(value);
    }
    frontMatterValue(text, "description", description, sizeof(description));

    /* The first one found wins, so a project can replace a global entry */
    if (nameUtf8 != NULL && findByName(scan->array, nameUtf8) == NULL) {
        entry = json_object_new_object();
        json_object_object_add(entry, "name", json_object_new_string(nameUtf8));
        json_object_object_add(entry, "description",
                               json_object_new_string(description));
        json_object_object_add(entry, "file", json_object_new_string(file));
        json_object_object_add(entry, "scope",
                               json_object_new_string(scan->scope));
        json_object_object_add(entry, "directory",
                               json_object_new_string(
                                   scan->skillDirectories
                                       ? (CONST_STRPTR)path
                                       : scan->directory));
        if (frontMatterValue(text, "model", value, sizeof(value)))
            json_object_object_add(entry, "model",
                                   json_object_new_string(value));
        if (frontMatterValue(text, "tools", value, sizeof(value)))
            json_object_object_add(entry, "tools",
                                   json_object_new_string(value));
        json_object_array_add(scan->array, entry);
    }
    if (nameUtf8 != NULL)
        FreeVec(nameUtf8);
    FreeVec(text);
}

static void scanCatalogDirectory(CONST_STRPTR directory,
                                 struct json_object *array,
                                 BOOL skillDirectories, CONST_STRPTR scope) {
    struct CatalogScan scan;
    scan.directory = directory;
    scan.array = array;
    scan.skillDirectories = skillDirectories;
    scan.scope = scope;
    scanDirectory(directory, catalogEntryFound, &scan);
}

static const struct AgentBuiltInSkill *findBuiltInSkill(CONST_STRPTR name) {
    ULONG i;
    for (i = 0; name != NULL && BUILT_IN_SKILLS[i].name != NULL; i++) {
        if (strcasecmp(BUILT_IN_SKILLS[i].name, name) == 0)
            return &BUILT_IN_SKILLS[i];
    }
    return NULL;
}

/* The drawers of the active project that may hold skills, commands and
 * subagents */
static CONST_STRPTR PROJECT_AGENT_FOLDERS[] = {".agents", ".claude", NULL};

/**
 * Find every skill the active project can use. This can run in the middle
 * of a task, as nothing keeps hold of a skill entry across a tool call.
 **/
static void loadSkillCatalog(void) {
    CONST_STRPTR project = activeProjectPath();
    ULONG i;

    if (skills != NULL)
        json_object_put(skills);
    skills = json_object_new_array();

    /* Built-in skills first, so no skill on disk can take their place */
    for (i = 0; BUILT_IN_SKILLS[i].name != NULL; i++) {
        struct json_object *entry = json_object_new_object();
        json_object_object_add(entry, "name",
                               json_object_new_string(BUILT_IN_SKILLS[i].name));
        json_object_object_add(
            entry, "description",
            json_object_new_string(BUILT_IN_SKILLS[i].description));
        json_object_object_add(entry, "file", json_object_new_string(""));
        json_object_object_add(entry, "scope",
                               json_object_new_string("builtin"));
        json_object_object_add(entry, "directory",
                               json_object_new_string(AGENT_GLOBAL_SKILLS_DIR));
        json_object_array_add(skills, entry);
    }
    if (project[0] != '\0') {
        for (i = 0; PROJECT_AGENT_FOLDERS[i] != NULL; i++) {
            UBYTE base[AGENT_PATH_LENGTH];
            UBYTE directory[AGENT_PATH_LENGTH];
            joinPath(base, sizeof(base), project, PROJECT_AGENT_FOLDERS[i]);
            joinPath(directory, sizeof(directory), base, "skills");
            scanCatalogDirectory(directory, skills, TRUE, "project");
        }
    }
    scanCatalogDirectory(AGENT_GLOBAL_SKILLS_DIR, skills, TRUE, "global");
}

/**
 * Find every skill, command and subagent the active project can use. Only
 * between tasks: a running subagent keeps hold of its entry.
 **/
static void loadCatalog(void) {
    CONST_STRPTR project = activeProjectPath();
    ULONG i;

    loadSkillCatalog();
    if (commands != NULL)
        json_object_put(commands);
    if (subagents != NULL)
        json_object_put(subagents);
    commands = json_object_new_array();
    subagents = json_object_new_array();

    if (project[0] != '\0') {
        for (i = 0; PROJECT_AGENT_FOLDERS[i] != NULL; i++) {
            UBYTE base[AGENT_PATH_LENGTH];
            UBYTE directory[AGENT_PATH_LENGTH];
            joinPath(base, sizeof(base), project, PROJECT_AGENT_FOLDERS[i]);
            joinPath(directory, sizeof(directory), base, "commands");
            scanCatalogDirectory(directory, commands, FALSE, "project");
            joinPath(directory, sizeof(directory), base, "agents");
            scanCatalogDirectory(directory, subagents, FALSE, "project");
        }
    }
    scanCatalogDirectory(AGENT_GLOBAL_COMMANDS_DIR, commands, FALSE, "global");
    scanCatalogDirectory(AGENT_GLOBAL_AGENTS_DIR, subagents, FALSE, "global");
}

static void describeCatalog(struct AgentBuffer *buffer,
                            struct json_object *array, CONST_STRPTR prefix) {
    ULONG count = array != NULL ? (ULONG)json_object_array_length(array) : 0;
    ULONG i;
    for (i = 0; i < count; i++) {
        struct json_object *entry = json_object_array_get_idx(array, i);
        CONST_STRPTR description = jsonString(entry, "description");
        agentBufferAppend(buffer, "- ");
        agentBufferAppend(buffer, prefix);
        agentBufferAppend(buffer, jsonString(entry, "name"));
        if (description[0] != '\0') {
            agentBufferAppend(buffer, ": ");
            agentBufferAppend(buffer, description);
        }
        agentBufferAppend(buffer, "\n");
    }
}

/* ------------------------------------------------------------------------
 * System prompt
 * ---------------------------------------------------------------------- */

#define AGENT_MAX_IMPORT_DEPTH 3
#define AGENT_MAX_INSTRUCTION_DRAWERS 16

/* The names an instruction file may have, in the order they are read */
static CONST_STRPTR INSTRUCTION_FILE_NAMES[] = {"AGENTS.md", "CLAUDE.md",
                                                NULL};

/**
 * Add a key to a set of paths, ignoring case as AmigaDOS does
 * @return TRUE if it was not in the set yet
 **/
static BOOL markSeen(struct json_object *set, CONST_STRPTR prefix,
                     CONST_STRPTR path) {
    UBYTE key[AGENT_PATH_LENGTH + 4];
    STRPTR p;
    if (set == NULL)
        return TRUE;
    snprintf(key, sizeof(key), "%s%s", prefix, path);
    for (p = key; *p != '\0'; p++) {
        if (*p >= 'A' && *p <= 'Z')
            *p += 'a' - 'A';
    }
    if (json_object_object_get_ex(set, key, NULL))
        return FALSE;
    json_object_object_add(set, key, json_object_new_boolean(TRUE));
    return TRUE;
}

static struct json_object *sessionInstructionsSeen(void) {
    if (instructionsSeen == NULL)
        instructionsSeen = json_object_new_object();
    return instructionsSeen;
}

/* A new session starts without any instructions from drawers */
static void forgetSeenInstructions(void) {
    if (instructionsSeen != NULL)
        json_object_put(instructionsSeen);
    instructionsSeen = NULL;
}

/**
 * The full name of a file or drawer, so the same one reached through an
 * assign or another path is recognised
 * @return TRUE if it exists
 **/
static BOOL canonicalPath(CONST_STRPTR path, STRPTR out, ULONG size) {
    BPTR lock = Lock(path, SHARED_LOCK);
    BOOL named = FALSE;
    if (lock != 0) {
        named = NameFromLock(lock, out, (LONG)size) ? TRUE : FALSE;
        UnLock(lock);
    }
    if (!named) {
        strncpy(out, path, size - 1);
        out[size - 1] = '\0';
    }
    return lock != 0;
}

/* Whether a text has more in it than blank lines and headings */
static BOOL hasInstructions(CONST_STRPTR text) {
    CONST_STRPTR line = text;
    while (line != NULL && *line != '\0') {
        CONST_STRPTR p = line;
        while (*p == ' ' || *p == '\t' || *p == '\r')
            p++;
        if (*p != '\n' && *p != '\0' && *p != '#')
            return TRUE;
        line = strchr(line, '\n');
        if (line != NULL)
            line++;
    }
    return FALSE;
}

/**
 * Add the text of an instruction file. A line holding only @path brings in
 * that file in its place, as Claude Code does, unless it was given already.
 * @param path the full name of the file
 **/
static void appendInstructionBody(struct AgentBuffer *buffer,
                                  CONST_STRPTR path, struct json_object *seen,
                                  ULONG depth) {
    STRPTR text = readTextFileUtf8(path);
    CONST_STRPTR line;
    ULONG length;
    if (text == NULL)
        return;
    length = strlen(text);
    if (length > AGENT_MAX_INSTRUCTION_BYTES) {
        length = AGENT_MAX_INSTRUCTION_BYTES;
        while (length > 0 && ((UBYTE)text[length] & 0xC0) == 0x80)
            length--;
        text[length] = '\0';
    }
    line = text;
    while (line != NULL && *line != '\0') {
        CONST_STRPTR end = strchr(line, '\n');
        ULONG lineLength = end != NULL ? (ULONG)(end - line) : strlen(line);
        UBYTE target[AGENT_PATH_LENGTH];
        ULONG targetLength = 0;
        BOOL isImport = FALSE;

        if (line[0] == '@' && lineLength > 1) {
            CONST_STRPTR p = line + 1;
            isImport = TRUE;
            while (p < line + lineLength && *p != '\r') {
                if (*p == ' ' || *p == '\t' ||
                    targetLength + 1 >= sizeof(target)) {
                    isImport = FALSE;
                    break;
                }
                target[targetLength++] = *p++;
            }
            target[targetLength] = '\0';
            isImport = isImport && targetLength > 0;
        }
        if (isImport) {
            UBYTE importPath[AGENT_PATH_LENGTH];
            UBYTE canonical[AGENT_PATH_LENGTH];
            STRPTR targetLocal = agentToLocal(target);
            CONST_STRPTR name = targetLocal != NULL ? targetLocal : "";
            while (name[0] == '.' && name[1] == '/')
                name += 2;
            if (strchr(name, ':') != NULL) {
                strncpy(importPath, name, sizeof(importPath) - 1);
                importPath[sizeof(importPath) - 1] = '\0';
            } else {
                UBYTE drawer[AGENT_PATH_LENGTH];
                strncpy(drawer, path, sizeof(drawer) - 1);
                drawer[sizeof(drawer) - 1] = '\0';
                *PathPart(drawer) = '\0';
                joinPath(importPath, sizeof(importPath), drawer, name);
            }
            if (targetLocal != NULL)
                FreeVec(targetLocal);
            if (canonicalPath(importPath, canonical, sizeof(canonical))) {
                /* Given already, or nested too deep: leave it out */
                if (depth < AGENT_MAX_IMPORT_DEPTH &&
                    markSeen(seen, "f:", canonical))
                    appendInstructionBody(buffer, canonical, seen, depth + 1);
            } else {
                /* Not a file, so it is text that starts with @ */
                agentBufferAppendLength(buffer, line, lineLength);
                agentBufferAppend(buffer, "\n");
            }
        } else {
            agentBufferAppendLength(buffer, line, lineLength);
            agentBufferAppend(buffer, "\n");
        }
        line = end != NULL ? end + 1 : NULL;
    }
    FreeVec(text);
}

/**
 * Add an instruction file under a heading that names it, unless it is in
 * the set of files given already
 * @param note what the file applies to, in UTF-8, or NULL
 * @return TRUE if anything was added
 **/
static BOOL appendInstructionFile(struct AgentBuffer *buffer,
                                  CONST_STRPTR path, CONST_STRPTR note,
                                  struct json_object *seen) {
    UBYTE canonical[AGENT_PATH_LENGTH];
    struct AgentBuffer body = {NULL, 0, 0};
    STRPTR pathUtf8;
    if (!canonicalPath(path, canonical, sizeof(canonical)))
        return FALSE;
    if (!markSeen(seen, "f:", canonical))
        return FALSE;
    appendInstructionBody(&body, canonical, seen, 0);
    if (body.data == NULL || !hasInstructions(body.data)) {
        agentBufferFree(&body);
        return FALSE;
    }
    pathUtf8 = agentToUtf8(canonical);
    agentBufferAppend(buffer, "\n\n# Instructions from ");
    agentBufferAppend(buffer, pathUtf8 != NULL ? pathUtf8 : "");
    if (note != NULL && note[0] != '\0') {
        agentBufferAppend(buffer, " (");
        agentBufferAppend(buffer, note);
        agentBufferAppend(buffer, ")");
    }
    agentBufferAppend(buffer, "\n\n");
    agentBufferAppend(buffer, body.data);
    if (pathUtf8 != NULL)
        FreeVec(pathUtf8);
    agentBufferFree(&body);
    return TRUE;
}

/**
 * Add the instruction files of the drawers on the way to a path the model
 * works with, the first time each drawer is reached in a session. Inside
 * the active project these are the drawers below the project drawer, whose
 * own files are in the system prompt already; anywhere else they are all
 * the drawers up to the root of the volume.
 * @param result the tool result, which is replaced
 * @param path the file or drawer in the local character set
 * @param isDirectory whether path is a drawer
 **/
static STRPTR addNearbyInstructions(STRPTR result, CONST_STRPTR path,
                                    BOOL isDirectory) {
    BPTR chain[AGENT_MAX_INSTRUCTION_DRAWERS];
    ULONG count = 0;
    BPTR lock;
    BPTR projectLock = 0;
    CONST_STRPTR project = activeProjectPath();
    struct json_object *seen = sessionInstructionsSeen();
    struct AgentBuffer found = {NULL, 0, 0};
    LONG i;

    if (path == NULL || path[0] == '\0')
        return result;
    lock = Lock(path, SHARED_LOCK);
    if (lock != 0 && !isDirectory) {
        BPTR parent = ParentDir(lock);
        UnLock(lock);
        lock = parent;
    } else if (lock == 0 && !isDirectory) {
        /* The file is gone or was never made; its drawer may still be
         * there */
        UBYTE drawer[AGENT_PATH_LENGTH];
        strncpy(drawer, path, sizeof(drawer) - 1);
        drawer[sizeof(drawer) - 1] = '\0';
        *PathPart(drawer) = '\0';
        if (drawer[0] != '\0')
            lock = Lock(drawer, SHARED_LOCK);
    }
    if (lock == 0)
        return result;
    if (project[0] != '\0')
        projectLock = Lock(project, SHARED_LOCK);

    /* Walk up from the drawer to the project drawer or the root */
    while (lock != 0) {
        if ((projectLock != 0 && SameLock(lock, projectLock) == LOCK_SAME) ||
            count >= AGENT_MAX_INSTRUCTION_DRAWERS) {
            UnLock(lock);
            break;
        }
        chain[count++] = lock;
        lock = ParentDir(lock);
    }
    if (projectLock != 0)
        UnLock(projectLock);

    /* Outer drawers first, since inner ones refine what they say */
    for (i = (LONG)count - 1; i >= 0; i--) {
        UBYTE drawer[AGENT_PATH_LENGTH];
        if (NameFromLock(chain[i], drawer, sizeof(drawer)) &&
            markSeen(seen, "d:", drawer)) {
            STRPTR drawerUtf8 = agentToUtf8(drawer);
            struct AgentBuffer note = {NULL, 0, 0};
            ULONG n;
            agentBufferAppend(&note, "for work in ");
            agentBufferAppend(&note, drawerUtf8 != NULL ? drawerUtf8 : "");
            for (n = 0; INSTRUCTION_FILE_NAMES[n] != NULL; n++) {
                UBYTE file[AGENT_PATH_LENGTH];
                joinPath(file, sizeof(file), drawer, INSTRUCTION_FILE_NAMES[n]);
                appendInstructionFile(&found, file, note.data, seen);
            }
            agentBufferFree(&note);
            if (drawerUtf8 != NULL)
                FreeVec(drawerUtf8);
        }
        UnLock(chain[i]);
    }

    if (found.data != NULL) {
        struct AgentBuffer combined = {NULL, 0, 0};
        agentBufferAppend(&combined, result != NULL ? result : "");
        agentBufferAppend(
            &combined,
            "\n\n[Instruction files were found in the drawers on the way to "
            "this path. Follow them for work in those drawers.]");
        agentBufferAppend(&combined, found.data);
        agentBufferFree(&found);
        if (result != NULL)
            FreeVec(result);
        return bufferTake(&combined);
    }
    return result;
}

/* Append a drawer from the settings to the prompt, in UTF-8 */
static void appendDrawer(struct AgentBuffer *buffer, CONST_STRPTR drawer) {
    STRPTR utf8 = agentToUtf8(drawer);
    agentBufferAppend(buffer, utf8 != NULL ? utf8 : drawer);
    if (utf8 != NULL)
        FreeVec(utf8);
}

/**
 * Where downloads and programs go, and how packages with an installer are
 * installed: always with the installer, gone through by the user or by the
 * agent as the user chose
 **/
static void appendInstallingSection(struct AgentBuffer *buffer) {
    CONST_STRPTR downloads = agentGetDownloadDrawer();
    CONST_STRPTR programs = agentGetInstallDrawer();

    agentBufferAppend(buffer,
                      "\n\n# Downloading and installing software\n\n"
                      "- Downloads: ");
    if (downloads[0] != '\0') {
        agentBufferAppend(buffer, "save the files you download in ");
        appendDrawer(buffer, downloads);
        agentBufferAppend(buffer, " unless the user names another place");
    } else {
        agentBufferAppend(buffer, "save the files you download in the "
                                  "project drawer, or in RAM: when no "
                                  "project is active, unless the user names "
                                  "another place");
    }
    agentBufferAppend(
        buffer,
        ". download_file saves there when you leave out path. Unpack an "
        "archive into a drawer of its own next to it.\n"
        "- Programs: ");
    if (programs[0] != '\0') {
        agentBufferAppend(buffer, "install programs in ");
        appendDrawer(buffer, programs);
        agentBufferAppend(buffer, ", each in a drawer of its own, unless the "
                                  "user names another place.");
    } else {
        agentBufferAppend(buffer, "the user has not chosen a drawer for "
                                  "programs. Use the one the installer "
                                  "suggests, or ask the user when there is "
                                  "no installer.");
    }
    agentBufferAppend(
        buffer,
        " A command-line tool that has to be in the command path to be used "
        "goes in C: instead, as do the commands in a package's C drawer. "
        "Libraries go in LIBS:, devices in DEVS: and fonts in FONTS:, as the "
        "package's documentation says.\n"
        "- Installers: when a package comes with an installer (an icon such "
        "as Install or Install-English whose default tool is Installer, or "
        "an install program), you MUST install it by calling run_installer "
        "with that icon, or with the drawer it was unpacked in. Never "
        "install such a package without its installer by copying its "
        "files, changing assigns or editing startup scripts yourself, even "
        "when that looks quicker, unless the user tells you to skip the "
        "installer. Look for the installer with list_directory after "
        "unpacking.\n- ");
    if (agentGetInstallerMode() == AGENT_INSTALLER_AGENT) {
        agentBufferAppend(
            buffer,
            "The user lets you go through installers yourself. "
            "run_installer opens the installer; then operate it with the "
            "screenshot, mouse and keyboard tools. Take a screenshot after "
            "every step and read each page before you answer it. Choose the "
            "Intermediate user level unless something you need is only "
            "offered to Experts, and install for real, not as a pretend "
            "run. When it asks where to install, choose ");
        if (programs[0] != '\0') {
            agentBufferAppend(buffer, "a drawer for the program in ");
            appendDrawer(buffer, programs);
        } else {
            agentBufferAppend(buffer, "what it suggests");
        }
        agentBufferAppend(
            buffer,
            ", or C: for command-line tools: create that drawer first if it "
            "does not exist, replace the text in the installer's drawer field "
            "with it, and check in a screenshot that the field shows exactly "
            "that path before you go on. Otherwise accept its suggestions "
            "unless the user asked for something else. Carry on until the "
            "installer has finished and closed, then check the result and "
            "report it, including anything the installer said must be done, "
            "such as a reboot.");
    } else {
        agentBufferAppend(
            buffer,
            "The user goes through installers themselves. run_installer "
            "opens the installer and waits until the user says they are "
            "done; do not operate it with the mouse or keyboard. Afterwards "
            "check the result and report it.");
    }
}

static STRPTR buildSystemPrompt(struct json_object *subagent) {
    static CONST_STRPTR approvalNotes[] = {
        "Reading local files is always allowed. The user is asked before a "
        "shell or host command, an ARexx command, an MCP tool, web access, "
        "image generation, desktop control or a file change runs, and may "
        "refuse it.",
        "Read-only mode is on: shell and host commands, ARexx commands, MCP "
        "tools, web access, image generation, desktop control and file "
        "changes are refused. Investigate and report instead.",
        "File writes and edits run without asking. The user is asked before "
        "a shell command, an ARexx command, an MCP tool, web access or image "
        "generation runs.",
        "Every tool runs without asking the user. Be careful with anything "
        "that deletes or overwrites data."};
    struct AgentBuffer buffer = {NULL, 0, 0};
    CONST_STRPTR project = activeProjectPath();

    if (subagent == NULL) {
        agentBufferAppend(
            &buffer,
            "You are AmigaGPT Agent, an assistant that carries out tasks on "
            "the user's own computer by calling tools. Work on the task until "
            "it is done, then give a short plain report of what you did and "
            "what you found. When a tool call is refused or fails, say so and "
            "carry on with what can still be done.");
    } else {
        STRPTR text = readTextFileUtf8(jsonString(subagent, "file"));
        agentBufferAppend(
            &buffer,
            "You are a subagent of AmigaGPT Agent. Carry out the task you are "
            "given with the tools you have, then reply with a complete report: "
            "it is the only thing the main agent will see.");
        if (text != NULL) {
            agentBufferAppend(&buffer, "\n\n");
            agentBufferAppend(&buffer, frontMatterBody(text));
            FreeVec(text);
        }
    }

    agentBufferAppend(&buffer, "\n\n# Environment\n\n");
#if defined(__AMIGAOS3__)
    agentBufferAppend(&buffer,
                      "This is an Amiga computer running AmigaOS 3 (68k).");
#elif defined(__AMIGAOS4__)
    agentBufferAppend(&buffer,
                      "This is a PowerPC Amiga computer running AmigaOS 4.");
#else
    agentBufferAppend(&buffer, "This is a PowerPC computer running MorphOS.");
#endif
    agentBufferAppend(
        &buffer,
        " The shell is AmigaDOS, not Unix:\n"
        "- Paths look like Device:Drawer/File. Devices include SYS:, RAM:, "
        "Work: and T:. A leading slash means the parent drawer.\n"
        "- list or dir (not ls), type (not cat), copy (not cp), delete (not "
        "rm), rename (not mv), makedir (not mkdir).\n"
        "- Wildcards are #? (any text) and ? (one character), not *.\n"
        "- Redirect with > and >>. Run ARexx scripts with rx.\n"
        "- Commands run without a keyboard and are given up on after a time "
        "limit. Do not start anything that waits for input or opens a window "
        "the user must close; start such programs with run >NIL: instead.\n"
        "- Assign NAME: with nothing after it removes that assign; it does "
        "not show it. List assigns with Assign alone or check one with "
        "Assign NAME: EXISTS. Never remove an assign unless the user asks.\n"
        "- You are running inside AmigaGPT. Do not send ARexx commands to "
        "AmigaGPT's own port and do not run askgpt.\n"
        "Files are stored in the ISO 8859-1 character set, and other Amiga "
        "programs read them that way. Write file contents that fit it: no "
        "emoji, typographic quotes, long dashes or other symbols outside it. "
#ifdef DAEMON
        /* The daemon hands replies to ARexx in the system codeset */
        "Keep your replies to it as well.\n");
#else
        /* The Agent tab shows replies in a UTF-8 view that draws emoji */
        "This applies only to files; your replies may use any character.\n");
#endif

    agentBufferAppend(
        &buffer,
        "The screenshot, mouse and keyboard tools operate the desktop the "
        "way a person would. They are slow and imprecise, so use them only "
        "when the shell, ARexx and file tools cannot do the job.\n");
    if (hostToolsAvailable()) {
        STRPTR hostInfo = agentToUtf8(hostInfoText);
        agentBufferAppend(
            &buffer,
            "This Amiga is emulated by Amiberry and the Host-Tools commands "
            "are installed, so the host computer can be reached:\n");
        agentBufferAppend(&buffer, hostInfo != NULL ? hostInfo : "");
        agentBufferAppend(
            &buffer,
            "\nThe host_command tool runs a command in the host's shell. "
            "These AmigaDOS commands also work in the shell tool: host-path "
            "<amiga path> prints the host path of a file on a volume the "
            "host can see, host-multiview <file or URL> opens it in the "
            "host's default program, host-clip copy <text> and host-clip "
            "paste use the host clipboard, host-notify <message> shows a "
            "host notification.\n");
        if (agentGetPreferHostTools()) {
            agentBufferAppend(
                &buffer,
                "The user prefers the host's programs: when a job can be done "
                "either with programs installed on this Amiga or with "
                "programs on the host, such as compiling, converting, "
                "packing, downloading or searching files, do it on the host, "
                "which is much faster. Work on the Amiga's files through "
                "their host paths. Stay on the Amiga for what must happen "
                "there, such as running and testing Amiga programs, ARexx, "
                "the desktop and Amiga settings.\n");
        } else {
            agentBufferAppend(
                &buffer,
                "Stay on the Amiga for anything it can do itself, and use "
                "the host only for what is impossible or impractical there, "
                "such as work that needs a modern program, a lot of memory "
                "or computing power.\n");
        }
        agentBufferAppend(
            &buffer,
            "To build a C or C++ project for an Amiga-like system on the "
            "host, first check with host_command whether Docker is "
            "installed and running. The host shell may start with only a "
            "minimal PATH that leaves out where Docker and other programs "
            "are installed, so on a Unix host begin each command with "
            "PATH=/usr/local/bin:/opt/homebrew/bin:$HOME/.docker/bin:$PATH "
            "(for example PATH=...; docker info) and only then decide that "
            "a program is missing. If Docker is running, use the "
            "sacredbanana/amiga-compiler image with the tag for the target: "
            "m68k-amigaos for AmigaOS 3 (m68k-amigaos-gcc), ppc-amigaos for "
            "AmigaOS 4 (ppc-amigaos-gcc), ppc-morphos for MorphOS "
            "(ppc-morphos-gcc). Mount the project's host path at /work, for "
            "example docker run --rm -v <host path>:/work "
            "sacredbanana/amiga-compiler:"
#if defined(__AMIGAOS4__)
            "ppc-amigaos"
#elif defined(__MORPHOS__)
            "ppc-morphos"
#else
            "m68k-amigaos"
#endif
            " make, and on a Unix host add -e USER=$(id -u) -e "
            "GROUP=$(id -g) so the files it writes belong to the user. The "
            "image has the SDK and tools in /opt/amiga. Without Docker, the "
            "same toolchain may be installed on the host in /opt/amiga: "
            "look for the compiler in /opt/amiga/bin and put that drawer on "
            "the PATH. Use the project's own build scripts or Makefile when "
            "it has them. A project on a volume the host shares gets the "
            "result in its own drawer; otherwise copy the result to the "
            "Amiga to run it. Unless the user says otherwise, build for this "
            "computer's system.\n");
#ifdef __AMIGAOS3__
        if (agentGetPreferHostTools())
            agentBufferAppend(&buffer,
                              "If the host has neither Docker nor a "
                              "toolchain, compile on the Amiga itself as "
                              "described next.\n");
        else
            agentBufferAppend(
                &buffer,
                "Because the user prefers the Amiga's own programs, compile "
                "on the Amiga itself first, as described next. Build on the "
                "host only when the Amiga has no compiler and the user does "
                "not want one installed, when the user asks for it, or when "
                "the build is too big for the Amiga.\n");
#endif
        if (hostInfo != NULL)
            FreeVec(hostInfo);
    }
#ifdef __AMIGAOS3__
    agentBufferAppend(
        &buffer,
        "To compile C or C++ on this Amiga itself, first find out whether "
        "GCC is installed with the shell command Assign GCC: EXISTS. It "
        "returns 0 when the GCC: assign exists and 5 when it does not, and "
        "never opens a requester. Do not look for GCC: with the file tools "
        "or with a command such as list or dir: when it does not exist, "
        "AmigaDOS would open a requester asking for the volume. If GCC: is "
        "not assigned, GCC 6.5.0b can be downloaded from "
        "https://aminet.net/dev/gcc/GCC6.5.0b-Native.lha and installed with "
        "its own installer, which puts gcc, g++ and the binutils in C: and "
        "assigns GCC: to the drawer it installs. It needs a 68020 or better "
        "and about 32 MB of Fast RAM, with a free block of about 15 MB (Avail "
        "shows the largest), plus 15 MB of disk in C: and 117 MB for its "
        "drawer, so tell the user and ask before installing it unless they "
        "already asked for it. Compile with gcc -O2 -o <program> <source>; "
        "add -noixemul to link with libnix instead of newlib.\n");
#endif
    if (project[0] != '\0') {
        STRPTR projectUtf8 = agentToUtf8(project);
        agentBufferAppend(&buffer, "The active project is the drawer ");
        agentBufferAppend(&buffer, projectUtf8 != NULL ? projectUtf8 : "");
        agentBufferAppend(&buffer,
                          ". Shell commands start there and relative paths "
                          "are relative to it.\n");
        if (projectUtf8 != NULL)
            FreeVec(projectUtf8);
    } else {
        agentBufferAppend(&buffer, "No project is active, so always use full "
                                   "paths with a device name.\n");
    }
    agentBufferAppend(&buffer, approvalNotes[agentGetApprovalMode()]);
    appendInstallingSection(&buffer);

    if (subagent == NULL) {
        if (skills != NULL && json_object_array_length(skills) > 0) {
            agentBufferAppend(
                &buffer,
                "\n\n# Skills\n\nA skill is a set of instructions for one "
                "kind of task. When a task matches one of these, call "
                "load_skill with its name first and follow it:\n");
            describeCatalog(&buffer, skills, "");
        }
        agentBufferAppend(
            &buffer,
            "\n\n# Subagents\n\nUse run_subagent for a side task whose "
            "details you do not need, such as a broad search. Available "
            "subagents:\n- general: a general purpose agent with the same "
            "tools as you\n");
        describeCatalog(&buffer, subagents, "");
    }

    agentBufferAppend(
        &buffer,
        "\n\n# Instruction files\n\nAGENTS.md and CLAUDE.md files hold "
        "instructions for agents. The global one, " AGENT_GLOBAL_INSTRUCTIONS_PATH
        ", applies everywhere; one in a drawer applies to work in that drawer "
        "and below it. Those of the global file and the project drawer follow. "
        "When you work with a path in a drawer below the project drawer, or "
        "outside the project, the files of the drawers on the way to it are "
        "added to the tool result the first time, and you must follow them "
        "there too.");
    if (subagent == NULL)
        agentBufferAppend(
            &buffer,
            "\nThese files are how later agents learn what you found out. When "
            "the user asks you to remember something, or you learn something "
            "lasting that a later agent would need and could not easily find "
            "out (how to build, run or test the project, a rule the user gave, "
            "a pitfall you ran into), record it in the closest fitting file "
            "with edit_file: the AGENTS.md of the drawer it concerns, the "
            "project's own AGENTS.md (create it with write_file if there is "
            "none), or the global file for what applies to every project. "
            "Keep each entry short and correct, fix or remove entries that "
            "turned out to be wrong, and tell the user what you changed.");

    {
        /* Each file once, even when one imports another */
        struct json_object *seen = json_object_new_object();
        struct json_object *sessionSeen = sessionInstructionsSeen();
        appendInstructionFile(&buffer, AGENT_GLOBAL_INSTRUCTIONS_PATH,
                              "from the user, for every project", seen);
        if (project[0] != '\0') {
            UBYTE canonical[AGENT_PATH_LENGTH];
            ULONG n;
            for (n = 0; INSTRUCTION_FILE_NAMES[n] != NULL; n++) {
                UBYTE path[AGENT_PATH_LENGTH];
                joinPath(path, sizeof(path), project, INSTRUCTION_FILE_NAMES[n]);
                appendInstructionFile(&buffer, path, "for this project", seen);
            }
            canonicalPath(project, canonical, sizeof(canonical));
            markSeen(seen, "d:", canonical);
        }
        /* The tool results need not give these again */
        {
            json_object_object_foreach(seen, key, value) {
                (void)value;
                if (!json_object_object_get_ex(sessionSeen, key, NULL))
                    json_object_object_add(sessionSeen, key,
                                           json_object_new_boolean(TRUE));
            }
        }
        json_object_put(seen);
    }
    return bufferTake(&buffer);
}

/* ------------------------------------------------------------------------
 * Tools
 * ---------------------------------------------------------------------- */

static const struct AgentToolDefinition *findBuiltInTool(CONST_STRPTR name) {
    ULONG i;
    for (i = 0; BUILT_IN_TOOLS[i].name != NULL; i++) {
        if (strcmp(BUILT_IN_TOOLS[i].name, name) == 0)
            return &BUILT_IN_TOOLS[i];
    }
    return NULL;
}

/* Whether a name is in a comma separated list */
static BOOL listContains(CONST_STRPTR list, CONST_STRPTR name) {
    ULONG nameLength = strlen(name);
    CONST_STRPTR p = list;
    while (p != NULL && *p != '\0') {
        while (*p == ' ' || *p == ',')
            p++;
        if (strncasecmp(p, name, nameLength) == 0 &&
            (p[nameLength] == '\0' || p[nameLength] == ',' ||
             p[nameLength] == ' '))
            return TRUE;
        p = strchr(p, ',');
    }
    return FALSE;
}

/**
 * Build the tool list for a request
 * @param allowSubagents whether run_subagent is offered
 * @param allowed a comma separated list of tool names to keep, or NULL or ""
 * for every tool
 **/
static struct json_object *buildTools(BOOL allowSubagents,
                                      CONST_STRPTR allowed) {
    struct json_object *tools = json_object_new_array();
    BOOL filter = allowed != NULL && allowed[0] != '\0';
    ULONG i;
    for (i = 0; BUILT_IN_TOOLS[i].name != NULL; i++) {
        const struct AgentToolDefinition *definition = &BUILT_IN_TOOLS[i];
        struct json_object *tool;
        struct json_object *schema;
        if (!allowSubagents && strcmp(definition->name, "run_subagent") == 0)
            continue;
        if (strcmp(definition->name, "load_skill") == 0 &&
            (skills == NULL || json_object_array_length(skills) == 0))
            continue;
        if (strcmp(definition->name, "host_command") == 0 &&
            !hostToolsAvailable())
            continue;
        if (filter && !listContains(allowed, definition->name))
            continue;
        schema = json_tokener_parse(definition->schema);
        if (schema == NULL)
            continue;
        tool = json_object_new_object();
        json_object_object_add(tool, "name",
                               json_object_new_string(definition->name));
        json_object_object_add(tool, "description",
                               json_object_new_string(definition->description));
        json_object_object_add(tool, "parameters", schema);
        json_object_array_add(tools, tool);
    }
    if (!filter)
        agentMcpAppendTools(tools);
    return tools;
}

/* Turn a path from the model into a local path, relative to the project */
static void resolvePath(CONST_STRPTR pathUtf8, STRPTR out, ULONG size) {
    STRPTR local = agentToLocal(pathUtf8 != NULL ? pathUtf8 : "");
    CONST_STRPTR project = activeProjectPath();
    CONST_STRPTR path = local != NULL ? local : "";
    while (path[0] == '.' && path[1] == '/')
        path += 2;
    if (strcmp(path, ".") == 0)
        path = "";
    if (strchr(path, ':') != NULL || project[0] == '\0') {
        strncpy(out, path, size - 1);
        out[size - 1] = '\0';
    } else if (path[0] == '\0') {
        strncpy(out, project, size - 1);
        out[size - 1] = '\0';
    } else {
        joinPath(out, size, project, path);
    }
    if (local != NULL)
        FreeVec(local);
}

/**
 * Run a command line in a Shell without blocking the program.
 *
 * The command is started in the background and this waits for it while the
 * GUI keeps handling its events, so the window stays alive, Stop works, and
 * a command that never returns (one waiting for input, or one talking to
 * this program's own ARexx port) cannot freeze everything. A command that is
 * still running at the time limit is left running and reported as such.
 *
 * @param commandLocal the command line in the local character set
 * @param directory the drawer to run it in, or "" for none
 * @param exitCodeOut receives the return code, or -1 if it is not known
 * @param finishedOut receives whether the command ended in time
 * @return the output in the local character set. Free it with FreeVec()
 **/
static STRPTR runCommand(CONST_STRPTR commandLocal, CONST_STRPTR directory,
                         LONG *exitCodeOut, BOOL *finishedOut) {
    UBYTE scriptPath[64];
    UBYTE outputPath[64];
    UBYTE codePath[64];
    UBYTE commandLine[96];
    struct AgentBuffer script = {NULL, 0, 0};
    struct TagItem tags[6];
    LONG timeout = settingsGetInt("commandTimeout",
                                  AGENT_DEFAULT_COMMAND_TIMEOUT);
    LONG waitedTicks = 0;
    BPTR input;
    BPTR output;
    STRPTR text = NULL;
    STRPTR code;

    *exitCodeOut = -1;
    *finishedOut = FALSE;
    if (timeout < 5)
        timeout = AGENT_DEFAULT_COMMAND_TIMEOUT;

    /* Each command gets its own files, because the files of one that was
     * left running are still in use */
    commandCounter++;
    snprintf(scriptPath, sizeof(scriptPath), AGENT_COMMAND_FILE_FORMAT,
             commandCounter, "script");
    snprintf(outputPath, sizeof(outputPath), AGENT_COMMAND_FILE_FORMAT,
             commandCounter, "out");
    snprintf(codePath, sizeof(codePath), AGENT_COMMAND_FILE_FORMAT,
             commandCounter, "rc");

    /* FailAt keeps the script going after a failed command, so the last
     * line can record the return code */
    agentBufferAppend(&script, "FailAt 30000\n");
    if (directory != NULL && directory[0] != '\0') {
        agentBufferAppend(&script, "CD \"");
        agentBufferAppend(&script, directory);
        agentBufferAppend(&script, "\"\n");
    }
    agentBufferAppend(&script, commandLocal);
    agentBufferAppend(&script, "\nEcho >");
    agentBufferAppend(&script, codePath);
    agentBufferAppend(&script, " \"$RC\"\n");
    agentWriteFile(scriptPath, script.data, script.length);
    agentBufferFree(&script);

    /* A background Shell closes both streams itself when it ends. Input
     * comes from NIL: so nothing can sit waiting for the keyboard. */
    input = Open("NIL:", MODE_OLDFILE);
    output = Open(outputPath, MODE_NEWFILE);
    if (input == 0 || output == 0) {
        if (input != 0)
            Close(input);
        if (output != 0)
            Close(output);
        deleteDiskObject(scriptPath);
        return agentDuplicate("Error: could not create the temporary files.");
    }
    tags[0].ti_Tag = SYS_Input;
    tags[0].ti_Data = (ULONG)input;
    tags[1].ti_Tag = SYS_Output;
    tags[1].ti_Data = (ULONG)output;
    tags[2].ti_Tag = SYS_Asynch;
    tags[2].ti_Data = TRUE;
    tags[3].ti_Tag = NP_StackSize;
    tags[3].ti_Data = 32768;
    /* No "Please insert volume" requesters: nobody is watching for them,
     * so a bad device name should fail at once instead of waiting */
    tags[4].ti_Tag = NP_WindowPtr;
    tags[4].ti_Data = (ULONG)-1;
    tags[5].ti_Tag = TAG_DONE;
    tags[5].ti_Data = 0;
    snprintf(commandLine, sizeof(commandLine), "Execute %s", scriptPath);
    if (runShellCommand(commandLine, tags) == -1) {
        Close(input);
        Close(output);
        deleteDiskObject(outputPath);
        deleteDiskObject(scriptPath);
        return agentDuplicate("Error: the command could not be started.");
    }

    /* The Shell holds the output file open for writing until it ends, and
     * a file open for writing cannot be opened by anyone else. So the
     * command has finished once the file can be opened here. */
    while (waitedTicks < timeout * TICKS_PER_SECOND) {
        BPTR probe;
        if (!pumpRequestEvents())
            break;
        probe = Open(outputPath, MODE_OLDFILE);
        if (probe != 0) {
            Close(probe);
            *finishedOut = TRUE;
            break;
        }
        Delay(AGENT_COMMAND_POLL_TICKS);
        waitedTicks += AGENT_COMMAND_POLL_TICKS;
    }
    if (!*finishedOut)
        return agentDuplicate("");

    text = agentReadFile(outputPath, NULL);
    code = agentReadFile(codePath, NULL);
    if (code != NULL) {
        *exitCodeOut = strtol(code, NULL, 10);
        FreeVec(code);
    }
    deleteDiskObject(outputPath);
    deleteDiskObject(codePath);
    deleteDiskObject(scriptPath);
    return text != NULL ? text : agentDuplicate("");
}

/* Run a command and describe the outcome for the model, in UTF-8 */
static STRPTR runCommandForModel(CONST_STRPTR commandLocal,
                                 CONST_STRPTR directory, BOOL *isError) {
    struct AgentBuffer buffer = {NULL, 0, 0};
    LONG exitCode = -1;
    BOOL finished = FALSE;
    STRPTR output = runCommand(commandLocal, directory, &exitCode, &finished);
    STRPTR outputUtf8;
    UBYTE header[320];

    if (!finished) {
        if (output != NULL)
            FreeVec(output);
        *isError = TRUE;
        if (isRequestCancelled())
            return agentDuplicate("The user stopped the agent while this "
                                  "command was running.");
        snprintf(header, sizeof(header),
                 "The command did not finish within %ld seconds and was left "
                 "running in the background. Its output is not available. It "
                 "may be waiting for input or for a window to be closed.",
                 settingsGetInt("commandTimeout",
                                AGENT_DEFAULT_COMMAND_TIMEOUT));
        return agentDuplicate(header);
    }
    if (exitCode < 0)
        snprintf(header, sizeof(header), "Exit code: unknown\n");
    else
        snprintf(header, sizeof(header), "Exit code: %ld\n", exitCode);
    agentBufferAppend(&buffer, header);
    outputUtf8 = agentToUtf8(output != NULL ? output : "");
    agentBufferAppend(&buffer, outputUtf8 != NULL ? outputUtf8 : "");
    if (outputUtf8 != NULL)
        FreeVec(outputUtf8);
    if (output != NULL)
        FreeVec(output);
    if (exitCode >= 10)
        *isError = TRUE;
    return bufferTake(&buffer);
}

/* Run a shell command from the model in the project drawer */
static STRPTR runShellInProject(CONST_STRPTR commandUtf8, BOOL *isError) {
    STRPTR commandLocal = agentToLocal(commandUtf8);
    STRPTR result = runCommandForModel(commandLocal != NULL ? commandLocal : "",
                                       activeProjectPath(), isError);
    if (commandLocal != NULL)
        FreeVec(commandLocal);
    return result;
}

/* Whether a port name is this program's own ARexx port */
static BOOL isOwnArexxPort(CONST_STRPTR port) {
    STRPTR base = NULL;
    ULONG length;
    if (app == NULL || port == NULL)
        return FALSE;
    get(app, MUIA_Application_Base, &base);
    if (base == NULL)
        return FALSE;
    length = strlen(base);
    while (*port == ' ')
        port++;
    return strncasecmp(port, base, length) == 0 &&
           (port[length] == '\0' || port[length] == ' ' ||
            port[length] == ':');
}

static STRPTR toolReadFile(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    LONG size = 0;
    LONG offset = 1;
    LONG limit = AGENT_DEFAULT_READ_LINES;
    LONG line = 1;
    LONG shown = 0;
    struct json_object *value;
    struct AgentBuffer buffer = {NULL, 0, 0};
    STRPTR raw;
    STRPTR text;
    CONST_STRPTR p;

    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    if (json_object_object_get_ex(arguments, "offset", &value))
        offset = json_object_get_int(value);
    if (json_object_object_get_ex(arguments, "limit", &value))
        limit = json_object_get_int(value);
    if (offset < 1)
        offset = 1;
    if (limit < 1)
        limit = AGENT_DEFAULT_READ_LINES;

    raw = agentReadFile(path, &size);
    if (raw == NULL) {
        *isError = TRUE;
        return agentDuplicate("Error: the file could not be opened.");
    }
    if ((ULONG)size > AGENT_MAX_FILE_BYTES ||
        (size > 0 && memchr(raw, '\0', size) != NULL)) {
        FreeVec(raw);
        *isError = TRUE;
        return agentDuplicate(
            (ULONG)size > AGENT_MAX_FILE_BYTES
                ? "Error: the file is too large to read."
                : "Error: this is a binary file, not text.");
    }
    if (textIsUtf8(raw)) {
        text = raw;
    } else {
        text = agentToUtf8(raw);
        FreeVec(raw);
    }
    if (text == NULL) {
        *isError = TRUE;
        return agentDuplicate("Error: out of memory.");
    }

    p = text;
    while (*p != '\0' && shown < limit) {
        CONST_STRPTR end = strchr(p, '\n');
        ULONG length = end != NULL ? (ULONG)(end - p) + 1 : strlen(p);
        if (line >= offset) {
            agentBufferAppendLength(&buffer, p, length);
            shown++;
        }
        line++;
        p += length;
    }
    if (*p != '\0') {
        UBYTE note[96];
        snprintf(note, sizeof(note),
                 "\n[More lines follow. Continue with offset %ld]", line);
        agentBufferAppend(&buffer, note);
    }
    FreeVec(text);
    if (buffer.data == NULL)
        return agentDuplicate("(The file is empty or has no such lines)");
    return bufferTake(&buffer);
}

static STRPTR toolWriteFile(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    UBYTE message[AGENT_PATH_LENGTH + 64];
    STRPTR content = agentToLocal(jsonString(arguments, "content"));
    STRPTR pathUtf8;
    BOOL ok;

    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    ensureParentDirectories(path);
    ok = content != NULL && agentWriteFile(path, content, strlen(content));
    pathUtf8 = agentToUtf8(path);
    if (ok) {
        snprintf(message, sizeof(message), "Wrote %lu bytes to %s",
                 (ULONG)strlen(content), pathUtf8 != NULL ? pathUtf8 : "");
    } else {
        *isError = TRUE;
        snprintf(message, sizeof(message), "Error: could not write %s",
                 pathUtf8 != NULL ? pathUtf8 : "");
    }
    if (pathUtf8 != NULL)
        FreeVec(pathUtf8);
    if (content != NULL)
        FreeVec(content);
    return agentDuplicate(message);
}

static STRPTR toolEditFile(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    CONST_STRPTR oldString = jsonString(arguments, "old_string");
    CONST_STRPTR newString = jsonString(arguments, "new_string");
    ULONG oldLength = strlen(oldString);
    struct json_object *value;
    struct AgentBuffer buffer = {NULL, 0, 0};
    BOOL replaceAll = FALSE;
    ULONG occurrences = 0;
    STRPTR text;
    STRPTR local;
    CONST_STRPTR p;
    CONST_STRPTR match;
    BOOL ok;

    if (json_object_object_get_ex(arguments, "replace_all", &value))
        replaceAll = json_object_get_boolean(value) ? TRUE : FALSE;
    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    *isError = TRUE;
    if (oldLength == 0)
        return agentDuplicate("Error: old_string is empty.");
    text = readTextFileUtf8(path);
    if (text == NULL)
        return agentDuplicate("Error: the file could not be opened.");

    for (p = text; (match = strstr(p, oldString)) != NULL;
         p = match + oldLength)
        occurrences++;
    if (occurrences == 0) {
        FreeVec(text);
        return agentDuplicate(
            "Error: old_string was not found in the file. Read the file "
            "again and copy the text exactly.");
    }
    if (occurrences > 1 && !replaceAll) {
        FreeVec(text);
        return agentDuplicate(
            "Error: old_string appears more than once. Include more of the "
            "surrounding text, or set replace_all.");
    }

    p = text;
    while ((match = strstr(p, oldString)) != NULL) {
        agentBufferAppendLength(&buffer, p, (ULONG)(match - p));
        agentBufferAppend(&buffer, newString);
        p = match + oldLength;
        if (!replaceAll)
            break;
    }
    agentBufferAppend(&buffer, p);
    FreeVec(text);

    local = agentToLocal(buffer.data != NULL ? buffer.data : "");
    agentBufferFree(&buffer);
    ok = local != NULL && agentWriteFile(path, local, strlen(local));
    if (local != NULL)
        FreeVec(local);
    if (!ok)
        return agentDuplicate("Error: the file could not be written.");
    *isError = FALSE;
    return agentDuplicate(occurrences > 1 ? "Replaced every occurrence."
                                          : "The file was edited.");
}

struct ListScan {
    struct AgentBuffer *buffer;
    ULONG count;
};

static void listEntryFound(CONST_STRPTR name, BOOL isDirectory,
                           APTR userData) {
    struct ListScan *scan = (struct ListScan *)userData;
    STRPTR nameUtf8;
    if (scan->count++ >= AGENT_MAX_LIST_ENTRIES)
        return;
    nameUtf8 = agentToUtf8(name);
    agentBufferAppend(scan->buffer, nameUtf8 != NULL ? nameUtf8 : "");
    agentBufferAppend(scan->buffer, isDirectory ? "/\n" : "\n");
    if (nameUtf8 != NULL)
        FreeVec(nameUtf8);
}

static STRPTR toolListDirectory(struct json_object *arguments,
                                BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    struct AgentBuffer buffer = {NULL, 0, 0};
    struct ListScan scan;
    scan.buffer = &buffer;
    scan.count = 0;
    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    if (!scanDirectory(path, listEntryFound, &scan)) {
        agentBufferFree(&buffer);
        *isError = TRUE;
        return agentDuplicate("Error: the drawer could not be read.");
    }
    if (scan.count > AGENT_MAX_LIST_ENTRIES)
        agentBufferAppend(&buffer, "[More entries were not listed]\n");
    if (buffer.data == NULL)
        return agentDuplicate("(The drawer is empty)");
    return bufferTake(&buffer);
}

struct SearchScan {
    CONST_STRPTR directory;
    CONST_STRPTR pattern;
    struct AgentBuffer *buffer;
    ULONG matches;
    ULONG depth;
};

static CONST_STRPTR findIgnoringCase(CONST_STRPTR text, ULONG length,
                                     CONST_STRPTR pattern,
                                     ULONG patternLength) {
    ULONG i;
    if (patternLength == 0 || length < patternLength)
        return NULL;
    for (i = 0; i + patternLength <= length; i++) {
        if (strncasecmp(text + i, pattern, patternLength) == 0)
            return text + i;
    }
    return NULL;
}

static void searchEntryFound(CONST_STRPTR name, BOOL isDirectory,
                             APTR userData) {
    struct SearchScan *scan = (struct SearchScan *)userData;
    UBYTE path[AGENT_PATH_LENGTH];
    LONG size = 0;
    STRPTR raw;
    STRPTR pathUtf8;
    CONST_STRPTR p;
    ULONG line = 1;
    ULONG patternLength = strlen(scan->pattern);

    if (scan->matches >= AGENT_MAX_SEARCH_MATCHES || isRequestCancelled())
        return;
    joinPath(path, sizeof(path), scan->directory, name);
    if (isDirectory) {
        struct SearchScan inner = *scan;
        if (scan->depth >= AGENT_MAX_SEARCH_DEPTH)
            return;
        inner.directory = path;
        inner.depth = scan->depth + 1;
        scanDirectory(path, searchEntryFound, &inner);
        scan->matches = inner.matches;
        return;
    }

    raw = agentReadFile(path, &size);
    if (raw == NULL)
        return;
    if ((ULONG)size > AGENT_MAX_SEARCH_FILE_BYTES ||
        (size > 0 && memchr(raw, '\0', size) != NULL)) {
        FreeVec(raw);
        return;
    }
    pathUtf8 = agentToUtf8(path);
    for (p = raw; *p != '\0' && scan->matches < AGENT_MAX_SEARCH_MATCHES;) {
        CONST_STRPTR end = strchr(p, '\n');
        ULONG length = end != NULL ? (ULONG)(end - p) : strlen(p);
        if (findIgnoringCase(p, length, scan->pattern, patternLength) != NULL) {
            UBYTE prefix[32];
            UBYTE lineText[240];
            STRPTR lineUtf8;
            ULONG copyLength =
                length < sizeof(lineText) - 1 ? length : sizeof(lineText) - 1;
            CopyMem((APTR)p, lineText, copyLength);
            lineText[copyLength] = '\0';
            lineUtf8 = textIsUtf8(lineText) ? agentDuplicate(lineText)
                                            : agentToUtf8(lineText);
            snprintf(prefix, sizeof(prefix), ":%lu: ", line);
            agentBufferAppend(scan->buffer, pathUtf8 != NULL ? pathUtf8 : "");
            agentBufferAppend(scan->buffer, prefix);
            agentBufferAppend(scan->buffer, lineUtf8 != NULL ? lineUtf8 : "");
            agentBufferAppend(scan->buffer, "\n");
            if (lineUtf8 != NULL)
                FreeVec(lineUtf8);
            scan->matches++;
        }
        line++;
        p += length;
        if (*p == '\n')
            p++;
    }
    if (pathUtf8 != NULL)
        FreeVec(pathUtf8);
    FreeVec(raw);
}

static STRPTR toolSearchFiles(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    struct AgentBuffer buffer = {NULL, 0, 0};
    struct SearchScan scan;
    /* Files are searched as stored, so match in the local character set */
    STRPTR pattern = agentToLocal(jsonString(arguments, "pattern"));

    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    if (pattern == NULL || pattern[0] == '\0') {
        if (pattern != NULL)
            FreeVec(pattern);
        *isError = TRUE;
        return agentDuplicate("Error: pattern is empty.");
    }
    scan.directory = path;
    scan.pattern = pattern;
    scan.buffer = &buffer;
    scan.matches = 0;
    scan.depth = 0;
    if (!scanDirectory(path, searchEntryFound, &scan)) {
        FreeVec(pattern);
        agentBufferFree(&buffer);
        *isError = TRUE;
        return agentDuplicate("Error: the drawer could not be read.");
    }
    FreeVec(pattern);
    if (scan.matches >= AGENT_MAX_SEARCH_MATCHES)
        agentBufferAppend(&buffer, "[More matches were not listed]\n");
    if (buffer.data == NULL)
        return agentDuplicate("No matches.");
    return bufferTake(&buffer);
}

static STRPTR toolIdentifyFile(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    STRPTR mime;
    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    if (!pathExists(path)) {
        *isError = TRUE;
        return agentDuplicate("Error: the file was not found.");
    }
    mime = detectMimeTypeFromContents(path);
    if (mime == NULL)
        return agentDuplicate("The file type could not be determined.");
    return mime;
}

static STRPTR toolArexx(struct json_object *arguments, BOOL *isError) {
    STRPTR port = agentToLocal(jsonString(arguments, "port"));
    STRPTR command = agentToLocal(jsonString(arguments, "command"));
    struct AgentBuffer script = {NULL, 0, 0};
    UBYTE rexxPath[64];
    UBYTE commandLine[96];
    STRPTR result;
    CONST_STRPTR p;

    if (port == NULL || command == NULL || port[0] == '\0') {
        if (port != NULL)
            FreeVec(port);
        if (command != NULL)
            FreeVec(command);
        *isError = TRUE;
        return agentDuplicate("Error: port and command are required.");
    }
    /* This program cannot answer its own port in the middle of a tool
     * call without running a second request inside the first */
    if (isOwnArexxPort(port)) {
        FreeVec(port);
        FreeVec(command);
        *isError = TRUE;
        return agentDuplicate(
            "Refused: that is the ARexx port of AmigaGPT itself, which is the "
            "program you are running in. You cannot send it commands.");
    }

    /* A script file avoids quoting the command for both the Shell and
     * ARexx. Single quotes are doubled, which is how ARexx escapes them. */
    agentBufferAppend(&script, "/* AmigaGPT agent */\nOPTIONS RESULTS\n"
                               "IF ~SHOW('P', '");
    for (p = port; *p != '\0'; p++) {
        if (*p == '\'')
            agentBufferAppend(&script, "'");
        agentBufferAppendLength(&script, p, 1);
    }
    agentBufferAppend(&script, "') THEN DO\n  SAY 'Error: no such port.'\n"
                               "  EXIT 10\nEND\nADDRESS '");
    for (p = port; *p != '\0'; p++) {
        if (*p == '\'')
            agentBufferAppend(&script, "'");
        agentBufferAppendLength(&script, p, 1);
    }
    agentBufferAppend(&script, "'\n'");
    for (p = command; *p != '\0'; p++) {
        if (*p == '\'')
            agentBufferAppend(&script, "'");
        if (*p == '\n' || *p == '\r')
            agentBufferAppend(&script, " ");
        else
            agentBufferAppendLength(&script, p, 1);
    }
    agentBufferAppend(&script, "'\nSAY 'RC=' || RC\n"
                               "IF RC = 0 & SYMBOL('RESULT') = 'VAR' THEN "
                               "SAY 'RESULT=' || RESULT\n");
    snprintf(rexxPath, sizeof(rexxPath), AGENT_COMMAND_FILE_FORMAT,
             commandCounter + 1, "rexx");
    agentWriteFile(rexxPath, script.data, script.length);
    agentBufferFree(&script);
    FreeVec(port);
    FreeVec(command);

    snprintf(commandLine, sizeof(commandLine), "RX %s", rexxPath);
    result = runCommandForModel(commandLine, "", isError);
    deleteDiskObject(rexxPath);
    return result;
}

static STRPTR toolListArexxPorts(BOOL *isError) {
    return runCommandForModel("RX \"SAY SHOW('P')\"", "", isError);
}

#define AGENT_MAX_REDIRECTS 5

/* Buffers of httpGetFollowing(), kept off the stack
 * (see __stack in main.c) */
struct HttpGetFollowingScratch {
    UBYTE current[2048];
    UBYTE path[2048];
    UBYTE location[2048];
};

static STRPTR httpGetFollowingBody(CONST_STRPTR url, LONG *statusOut,
                                   STRPTR headers, ULONG headersSize,
                                   ULONG *lengthOut,
                                   struct HttpGetFollowingScratch *scratch);

/**
 * GET a web address, following redirects
 * @param url the address
 * @param statusOut receives the final HTTP status
 * @param headers receives the final response headers
 * @param lengthOut receives the number of bytes in the body
 * @return the body. Free it with FreeVec(). NULL if nothing was received
 **/
static STRPTR httpGetFollowing(CONST_STRPTR url, LONG *statusOut,
                               STRPTR headers, ULONG headersSize,
                               ULONG *lengthOut) {
    struct HttpGetFollowingScratch *scratch =
        AllocVec(sizeof(*scratch), MEMF_ANY);
    STRPTR result;

    if (scratch == NULL) {
        return NULL;
    }
    result = httpGetFollowingBody(url, statusOut, headers, headersSize,
                                  lengthOut, scratch);
    FreeVec(scratch);
    return result;
}

static STRPTR httpGetFollowingBody(CONST_STRPTR url, LONG *statusOut,
                                   STRPTR headers, ULONG headersSize,
                                   ULONG *lengthOut,
                                   struct HttpGetFollowingScratch *scratch) {
    struct ChatRequestSettings chatSettings;
    UBYTE *current = scratch->current;
    const ULONG currentSize = sizeof(scratch->current);
    UBYTE host[256];
    UBYTE *path = scratch->path;
    const ULONG pathSize = sizeof(scratch->path);
    UWORD port = 0;
    BOOL useSSL = TRUE;
    ULONG hop;

    strncpy(current, url, currentSize - 1);
    current[currentSize - 1] = '\0';
    configGetActiveChatRequestSettings(&chatSettings);
    for (hop = 0; hop <= AGENT_MAX_REDIRECTS; hop++) {
        CONST_STRPTR line;
        STRPTR body;
        UBYTE *location = scratch->location;
        const ULONG locationSize = sizeof(scratch->location);

        if (!parseHttpUrl(current, host, sizeof(host), &port, path,
                          pathSize, &useSSL))
            return NULL;
        body = httpSendRequestBinary(
            "GET", host, port, useSSL, path, "Accept: */*\r\n", NULL,
            chatSettings.useProxy, chatSettings.proxyHost,
            chatSettings.proxyPort, chatSettings.proxyUsesSSL,
            chatSettings.proxyRequiresAuth, chatSettings.proxyUsername,
            chatSettings.proxyPassword, statusOut, headers, headersSize,
            lengthOut);
        if (body == NULL || *statusOut < 300 || *statusOut > 399)
            return body;

        location[0] = '\0';
        for (line = headers; line != NULL && *line != '\0';) {
            if (strncasecmp(line, "Location:", 9) == 0) {
                CONST_STRPTR value = line + 9;
                ULONG i = 0;
                while (*value == ' ')
                    value++;
                while (value[i] != '\0' && value[i] != '\r' &&
                       value[i] != '\n' && i + 1 < locationSize) {
                    location[i] = value[i];
                    i++;
                }
                location[i] = '\0';
                break;
            }
            line = strchr(line, '\n');
            if (line != NULL)
                line++;
        }
        if (location[0] == '\0')
            return body;
        FreeVec(body);
        if (location[0] == '/')
            /* An address on the same server */
            snprintf(current, currentSize, "%s://%s:%d%s",
                     useSSL ? "https" : "http", host, port, location);
        else {
            strncpy(current, location, currentSize - 1);
            current[currentSize - 1] = '\0';
        }
    }
    return NULL;
}

static STRPTR toolFetchUrl(struct json_object *arguments, BOOL *isError) {
    struct AgentBuffer buffer = {NULL, 0, 0};
    UBYTE headers[2048];
    UBYTE line[64];
    LONG status = 0;
    ULONG length = 0;
    STRPTR body;
    STRPTR bodyUtf8;

    *isError = TRUE;
    body = httpGetFollowing(jsonString(arguments, "url"), &status, headers,
                            sizeof(headers), &length);
    if (body == NULL)
        return agentDuplicate("Error: nothing was received. Check that the "
                              "address starts with http:// or https://.");
    if (length > 0 && memchr(body, '\0', length) != NULL) {
        FreeVec(body);
        return agentDuplicate("Error: this address serves a file that is not "
                              "text. Use download_file to save it.");
    }
    snprintf(line, sizeof(line), "HTTP status: %ld\n\n", status);
    agentBufferAppend(&buffer, line);
    bodyUtf8 = textIsUtf8(body) ? agentDuplicate(body) : agentToUtf8(body);
    agentBufferAppend(&buffer, bodyUtf8 != NULL ? bodyUtf8 : "");
    if (bodyUtf8 != NULL)
        FreeVec(bodyUtf8);
    FreeVec(body);
    *isError = status >= 400 ? TRUE : FALSE;
    return bufferTake(&buffer);
}

/* The drawer downloads go in when no path is given */
static CONST_STRPTR downloadDrawer(void) {
    CONST_STRPTR drawer = agentGetDownloadDrawer();
    if (drawer[0] == '\0')
        drawer = activeProjectPath();
    return drawer[0] != '\0' ? drawer : (CONST_STRPTR) "RAM:";
}

/* The file name at the end of a web address, decoded, in the local
 * character set, or "download" when it has none */
static void fileNameFromUrl(CONST_STRPTR url, STRPTR out, ULONG size) {
    UBYTE utf8[256];
    CONST_STRPTR start = url;
    CONST_STRPTR p;
    STRPTR local;
    ULONG length = 0;

    p = strstr(url, "://");
    if (p != NULL)
        start = p + 3;
    for (p = start; *p != '\0' && *p != '?' && *p != '#'; p++) {
        if (*p == '/')
            start = p + 1;
    }
    for (p = start; *p != '\0' && *p != '?' && *p != '#' &&
                    length + 1 < sizeof(utf8);
         p++) {
        UBYTE c = *p;
        if (c == '%' && p[1] != '\0' && p[2] != '\0') {
            UBYTE hex[3];
            hex[0] = p[1];
            hex[1] = p[2];
            hex[2] = '\0';
            c = (UBYTE)strtol(hex, NULL, 16);
            p += 2;
        }
        /* Nothing that AmigaDOS would read as a device or drawer */
        if (c == ':' || c == '/' || c < 32)
            c = '_';
        utf8[length++] = c;
    }
    utf8[length] = '\0';
    local = agentToLocal(utf8);
    strncpy(out, local != NULL && local[0] != '\0' ? local : "download",
            size - 1);
    out[size - 1] = '\0';
    if (local != NULL)
        FreeVec(local);
}

static void noEntry(CONST_STRPTR name, BOOL isDirectory, APTR userData) {}

static BOOL isDrawer(CONST_STRPTR path) {
    return scanDirectory(path, noEntry, NULL);
}

static STRPTR toolDownloadFile(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    UBYTE name[128];
    UBYTE headers[2048];
    UBYTE message[AGENT_PATH_LENGTH + 64];
    CONST_STRPTR url = jsonString(arguments, "url");
    CONST_STRPTR pathArgument = jsonString(arguments, "path");
    LONG status = 0;
    ULONG length = 0;
    STRPTR body;
    STRPTR pathUtf8;
    BOOL saved;

    *isError = TRUE;
    /* With no path, or a drawer as the path, the file keeps its name from
     * the address */
    fileNameFromUrl(url, name, sizeof(name));
    if (pathArgument[0] == '\0') {
        joinPath(path, sizeof(path), downloadDrawer(), name);
    } else {
        ULONG pathLength;
        resolvePath(pathArgument, path, sizeof(path));
        pathLength = strlen(path);
        if (pathLength > 0 &&
            (path[pathLength - 1] == ':' || path[pathLength - 1] == '/' ||
             isDrawer(path))) {
            if (path[pathLength - 1] == '/')
                path[pathLength - 1] = '\0';
            AddPart(path, name, sizeof(path));
        }
    }
    body = httpGetFollowing(url, &status, headers, sizeof(headers), &length);
    if (body == NULL)
        return agentDuplicate("Error: nothing was received. Check that the "
                              "address starts with http:// or https://.");
    if (status != 200 || length == 0) {
        FreeVec(body);
        snprintf(message, sizeof(message),
                 "Error: the server answered with HTTP status %ld and no "
                 "file was saved.",
                 status);
        return agentDuplicate(message);
    }
    ensureParentDirectories(path);
    saved = agentWriteFile(path, body, length);
    FreeVec(body);
    if (!saved)
        return agentDuplicate("Error: the file could not be written.");
    pathUtf8 = agentToUtf8(path);
    snprintf(message, sizeof(message), "Saved %lu bytes to %s", length,
             pathUtf8 != NULL ? pathUtf8 : "");
    if (pathUtf8 != NULL)
        FreeVec(pathUtf8);
    *isError = FALSE;
    return agentDuplicate(message);
}

/* ------------------------------------------------------------------------
 * Installers
 * ---------------------------------------------------------------------- */

#define AGENT_INSTALLER_SEARCH_DEPTH 2
#define AGENT_INSTALLER_MAX_DRAWERS 8

struct InstallerSearch {
    UBYTE best[108];
    LONG bestScore;
    UBYTE drawers[AGENT_INSTALLER_MAX_DRAWERS][108];
    ULONG drawerCount;
};

static BOOL containsNoCase(CONST_STRPTR text, CONST_STRPTR part) {
    ULONG partLength = strlen(part);
    for (; *text != '\0'; text++) {
        if (strncasecmp(text, part, partLength) == 0)
            return TRUE;
    }
    return FALSE;
}

/**
 * How much an entry looks like the icon of a package's installer: Install,
 * Install-English, Install_AmiSSL. Not the Installer program a package may
 * bring along, and not its documents.
 * @return 0 for no, more for a better match
 **/
static LONG installerIconScore(CONST_STRPTR name) {
    static CONST_STRPTR documents[] = {".guide", ".readme", ".txt", ".doc",
                                       ".html", ".pdf", NULL};
    UBYTE base[108];
    ULONG length = strlen(name);
    CONST_STRPTR dot;
    LONG score = 1;
    ULONG i;

    if (length <= 5 || length - 5 >= sizeof(base) ||
        strcasecmp(name + length - 5, ".info") != 0)
        return 0;
    memcpy(base, name, length - 5);
    base[length - 5] = '\0';
    if (strncasecmp(base, "Install", 7) != 0 ||
        strcasecmp(base, "Installer") == 0)
        return 0;
    dot = strrchr(base, '.');
    for (i = 0; dot != NULL && documents[i] != NULL; i++) {
        if (strcasecmp(dot, documents[i]) == 0)
            return 0;
    }
    if (strcasecmp(base, "Install") == 0)
        score += 1;
    /* The English one, when there is one per language */
    if (containsNoCase(base, "English"))
        score += 2;
    return score;
}

static void installerEntryFound(CONST_STRPTR name, BOOL isDirectory,
                                APTR userData) {
    struct InstallerSearch *search = (struct InstallerSearch *)userData;
    LONG score;
    if (isDirectory) {
        if (search->drawerCount < AGENT_INSTALLER_MAX_DRAWERS &&
            strlen(name) < sizeof(search->drawers[0]))
            strcpy(search->drawers[search->drawerCount++], name);
        return;
    }
    score = installerIconScore(name);
    if (score > search->bestScore) {
        ULONG length = strlen(name) - 5;
        memcpy(search->best, name, length);
        search->best[length] = '\0';
        search->bestScore = score;
    }
}

/**
 * Look for an installer icon in a drawer, then in the drawers inside it,
 * where an archive usually unpacks its package
 * @param out receives the installer without .info
 **/
static BOOL findInstaller(CONST_STRPTR drawer, STRPTR out, ULONG size,
                          ULONG depth) {
    struct InstallerSearch *search =
        AllocVec(sizeof(struct InstallerSearch), MEMF_ANY | MEMF_CLEAR);
    BOOL found = FALSE;
    ULONG i;
    if (search == NULL)
        return FALSE;
    if (scanDirectory(drawer, installerEntryFound, search)) {
        if (search->bestScore > 0) {
            joinPath(out, size, drawer, search->best);
            /* The icon of a drawer called Install is not an installer */
            found = !isDrawer(out);
        }
        for (i = 0; !found && depth > 0 && i < search->drawerCount; i++) {
            UBYTE inner[AGENT_PATH_LENGTH];
            joinPath(inner, sizeof(inner), drawer, search->drawers[i]);
            found = findInstaller(inner, out, size, depth - 1);
        }
    }
    FreeVec(search);
    return found;
}

/**
 * Have Workbench open an icon as if the user had double-clicked it, so an
 * Installer script starts with its tooltypes just as it does by hand.
 * Needs workbench.library V44 (AmigaOS 3.5 or later, AmigaOS 4, MorphOS).
 **/
static BOOL openWithWorkbench(CONST_STRPTR path) {
    BOOL opened = FALSE;
    struct Library *WorkbenchBase = OpenLibrary("workbench.library", 44);
    if (WorkbenchBase == NULL)
        return FALSE;
#ifdef __AMIGAOS4__
    {
        struct WorkbenchIFace *IWorkbench = (struct WorkbenchIFace *)GetInterface(
            WorkbenchBase, "main", 1, NULL);
        if (IWorkbench != NULL) {
            opened = OpenWorkbenchObjectA(path, NULL);
            DropInterface((struct Interface *)IWorkbench);
        }
    }
#else
    opened = OpenWorkbenchObjectA((STRPTR)path, NULL);
#endif
    CloseLibrary(WorkbenchBase);
    return opened;
}

/**
 * Start an installer icon. Workbench does it when it is running; when
 * another desktop such as Directory Opus replaces it, OpenWorkbenchObjectA()
 * fails, so the WBRun command (AmigaOS 3.2 and 4, or WBStarter, which uses
 * wbstart.library) starts it instead.
 **/
static BOOL openInstaller(CONST_STRPTR path) {
    UBYTE command[AGENT_PATH_LENGTH + 16];
    LONG exitCode = -1;
    BOOL finished = FALSE;
    STRPTR output;
    if (openWithWorkbench(path))
        return TRUE;
    snprintf(command, sizeof(command), "WBRun \"%s\"", path);
    output = runCommand(command, "", &exitCode, &finished);
    if (output != NULL)
        FreeVec(output);
    return finished && exitCode == 0;
}

/**
 * Ask whether the installer finished, in a system requester moved to the
 * bottom of the screen so it does not cover the installer's window. The
 * requester is polled rather than waited on, so the GUI and Stop keep
 * working. Falls back to a MUI requester if Intuition cannot open one.
 * @param body the question, with any '%' already doubled
 * @return 1 for Finished, 0 for Not installed or Stop
 **/
static LONG askBesideInstaller(CONST_STRPTR body) {
    struct EasyStruct easy;
    struct Window *reference = NULL;
    struct Window *requester;
    UBYTE buttons[128];
    CONST_STRPTR from = STRING_AGENT_INSTALLER_BUTTONS;
    ULONG used = 0;
    ULONG idcmp = 0;
    LONG answer = -2;

    /* EasyRequest gadget text has no '*' default or '_' shortcut marks */
    for (; *from != '\0' && used < sizeof(buttons) - 1; from++) {
        if (*from != '*' && *from != '_')
            buttons[used++] = *from;
    }
    buttons[used] = '\0';

#ifndef DAEMON
    if (requesterWindow != NULL)
        get(requesterWindow, MUIA_Window_Window, &reference);
#endif
    memset(&easy, 0, sizeof(easy));
    easy.es_StructSize = sizeof(struct EasyStruct);
    easy.es_Title = (UBYTE *)STRING_AGENT_INSTALLER_TITLE;
    easy.es_TextFormat = (UBYTE *)body;
    easy.es_GadgetFormat = buttons;
    requester = BuildEasyRequestArgs(reference, &easy, 0, NULL);
    /* 0 or 1 instead of a window means it could not open */
    if ((ULONG)requester <= 1) {
        return MUI_Request(app, requesterWindow,
#ifdef __MORPHOS__
                           NULL,
#else
                           MUIV_Requester_Image_Info,
#endif
                           STRING_AGENT_INSTALLER_TITLE,
                           STRING_AGENT_INSTALLER_BUTTONS, (STRPTR)body,
                           TAG_DONE);
    }
    if (requester->WScreen != NULL) {
        WORD down = requester->WScreen->Height - requester->TopEdge -
                    requester->Height;
        if (down > 0)
            MoveWindow(requester, 0, down);
    }
    while (answer == -2 || answer == -1) {
        if (!pumpRequestEvents()) {
            answer = 0;
            break;
        }
        answer = SysReqHandler(requester, &idcmp, FALSE);
        if (answer == -2 || answer == -1)
            Delay(5);
    }
    FreeSysRequest(requester);
    return answer;
}

/**
 * Wait while the user goes through an installer
 * @param opened whether Workbench opened it, or the user has to
 * @return TRUE if the user says it finished
 **/
static BOOL waitForUserInstall(CONST_STRPTR installer, BOOL opened) {
    struct AgentBuffer text = {NULL, 0, 0};
    struct AgentBuffer body = {NULL, 0, 0};
    UBYTE line[AGENT_PATH_LENGTH + 512];
    CONST_STRPTR programs = agentGetInstallDrawer();
    CONST_STRPTR p;
    LONG answer;

    /* The question has to be seen, so the windows come back for it */
    showAfterDesktop();
    snprintf(line, sizeof(line),
             opened ? STRING_AGENT_INSTALLER_OPENED
                    : STRING_AGENT_INSTALLER_OPEN_IT,
             installer);
    agentBufferAppend(&text, line);
    if (programs[0] != '\0') {
        snprintf(line, sizeof(line), STRING_AGENT_INSTALLER_DRAWER, programs);
        agentBufferAppend(&text, "\n\n");
        agentBufferAppend(&text, line);
    }
    agentBufferAppend(&text, "\n\n");
    agentBufferAppend(&text, STRING_AGENT_INSTALLER_WHEN_DONE);
    /* The requester treats its text as a format string */
    for (p = text.data != NULL ? text.data : ""; *p != '\0'; p++) {
        if (*p == '%')
            agentBufferAppend(&body, "%");
        agentBufferAppendLength(&body, p, 1);
    }
    agentBufferFree(&text);
    answer = askBesideInstaller(body.data != NULL ? body.data : (STRPTR) "");
    agentBufferFree(&body);
    return answer == 1;
}

static STRPTR toolRunInstaller(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    UBYTE installer[AGENT_PATH_LENGTH];
    struct AgentBuffer result = {NULL, 0, 0};
    STRPTR installerUtf8;
    ULONG length;
    BOOL opened;

    *isError = TRUE;
    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    length = strlen(path);
    if (length > 5 && strcasecmp(path + length - 5, ".info") == 0)
        path[length - 5] = '\0';
    if (path[0] == '\0')
        return agentDuplicate("Error: path is empty.");
    if (isDrawer(path)) {
        if (!findInstaller(path, installer, sizeof(installer),
                           AGENT_INSTALLER_SEARCH_DEPTH))
            return agentDuplicate(
                "Error: no installer icon was found in that drawer. List it "
                "and give the path of the installer icon.");
    } else {
        UBYTE icon[AGENT_PATH_LENGTH + 8];
        snprintf(icon, sizeof(icon), "%s.info", path);
        if (!pathExists(path) && !pathExists(icon))
            return agentDuplicate("Error: there is no installer at that "
                                  "path.");
        strncpy(installer, path, sizeof(installer) - 1);
        installer[sizeof(installer) - 1] = '\0';
    }

    opened = openInstaller(installer);
    installerUtf8 = agentToUtf8(installer);
    if (agentGetInstallerMode() == AGENT_INSTALLER_AGENT) {
        if (!opened) {
            agentBufferAppend(&result, "Error: neither Workbench nor WBRun "
                                       "could open the installer ");
            agentBufferAppend(&result,
                              installerUtf8 != NULL ? installerUtf8 : "");
            agentBufferAppend(&result, ". Open its drawer and double-click "
                                       "its icon with the mouse tool, or "
                                       "tell the user where it is.");
        } else {
            agentBufferAppend(&result, "Workbench opened the installer ");
            agentBufferAppend(&result,
                              installerUtf8 != NULL ? installerUtf8 : "");
            agentBufferAppend(
                &result,
                ". Its window may take a few seconds to appear. Go through it "
                "now with the screenshot, mouse and keyboard tools, starting "
                "with a screenshot, until it has finished and closed.");
            *isError = FALSE;
        }
    } else if (waitForUserInstall(installer, opened)) {
        agentBufferAppend(&result, "The user went through the installer ");
        agentBufferAppend(&result, installerUtf8 != NULL ? installerUtf8 : "");
        agentBufferAppend(&result, " and says it has finished. Check that "
                                   "the program was installed, then "
                                   "report.");
        *isError = FALSE;
    } else {
        agentBufferAppend(&result, "The user says the installer ");
        agentBufferAppend(&result, installerUtf8 != NULL ? installerUtf8 : "");
        agentBufferAppend(&result,
                          " did not finish: it was cancelled or failed. Do "
                          "not install the package another way; ask the "
                          "user what happened.");
    }
    if (installerUtf8 != NULL)
        FreeVec(installerUtf8);
    return bufferTake(&result);
}

static STRPTR toolGenerateImage(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    UBYTE message[AGENT_PATH_LENGTH + 64];
    STRPTR prompt = agentToLocal(jsonString(arguments, "prompt"));
    STRPTR pathUtf8;
    BOOL ok;

    *isError = TRUE;
    if (prompt == NULL || prompt[0] == '\0') {
        if (prompt != NULL)
            FreeVec(prompt);
        return agentDuplicate("Error: prompt is empty.");
    }
    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    ensureParentDirectories(path);
    ok = createImageFile(prompt, path) && pathExists(path);
    FreeVec(prompt);
    if (!ok)
        return agentDuplicate("Error: the picture could not be generated. "
                              "Check the image provider settings.");
    pathUtf8 = agentToUtf8(path);
    snprintf(message, sizeof(message), "Saved the picture to %s",
             pathUtf8 != NULL ? pathUtf8 : "");
    if (pathUtf8 != NULL)
        FreeVec(pathUtf8);
    *isError = FALSE;
    return agentDuplicate(message);
}

/**
 * Whether this Amiga is emulated and has the Host-Tools commands, which
 * reach the host computer through the emulator
 * (https://github.com/BlitterStudio/host-tools). Checked once.
 **/
static BOOL hostToolsAvailable(void) {
    if (hostToolsState < 0) {
        hostToolsState = 0;
        hostInfoText[0] = '\0';
        if (pathExists("C:host-shell") && pathExists("C:host-info")) {
            LONG exitCode = -1;
            BOOL finished = FALSE;
            /* host-info fails when there is no emulator underneath */
            STRPTR output = runCommand("C:host-info", "", &exitCode, &finished);
            if (finished && exitCode == 0 && output != NULL &&
                strstr(output, "OS:") != NULL) {
                strncpy(hostInfoText, output, sizeof(hostInfoText) - 1);
                hostInfoText[sizeof(hostInfoText) - 1] = '\0';
                hostToolsState = 1;
            }
            if (output != NULL)
                FreeVec(output);
        }
    }
    return hostToolsState == 1;
}

BOOL agentHostToolsAvailable(void) { return hostToolsAvailable(); }

static STRPTR toolHostCommand(struct json_object *arguments, BOOL *isError) {
    STRPTR command = agentToLocal(jsonString(arguments, "command"));
    struct AgentBuffer line = {NULL, 0, 0};
    STRPTR result;
    CONST_STRPTR p;

    *isError = TRUE;
    if (command == NULL || command[0] == '\0') {
        if (command != NULL)
            FreeVec(command);
        return agentDuplicate("Error: command is empty.");
    }
    if (!hostToolsAvailable()) {
        FreeVec(command);
        return agentDuplicate("Error: the host tools are not available.");
    }
    /* host-shell passes a single argument to the host shell untouched, so
     * the whole command goes in one AmigaDOS string. Inside it an asterisk
     * escapes the characters the Amiga Shell would otherwise act on. */
    agentBufferAppend(&line, "C:host-shell \"");
    for (p = command; *p != '\0'; p++) {
        if (*p == '\n')
            agentBufferAppend(&line, "*N");
        else if (*p == '\r')
            continue;
        else {
            if (*p == '*' || *p == '"' || *p == '$' || *p == '`')
                agentBufferAppend(&line, "*");
            agentBufferAppendLength(&line, p, 1);
        }
    }
    agentBufferAppend(&line, "\"");
    FreeVec(command);
    *isError = FALSE;
    result = runCommandForModel(line.data, "", isError);
    agentBufferFree(&line);
    return result;
}

static STRPTR toolScreenshot(struct json_object *arguments, BOOL *isError) {
    UBYTE path[AGENT_PATH_LENGTH];
    UBYTE description[768];
    CONST_STRPTR pathArgument = jsonString(arguments, "path");
    STRPTR image = NULL;

    path[0] = '\0';
    if (pathArgument[0] != '\0') {
        resolvePath(pathArgument, path, sizeof(path));
        ensureParentDirectories(path);
    }
    hideForDesktop();
    if (!agentDesktopScreenshot(&image, description, sizeof(description),
                                path[0] != '\0' ? (CONST_STRPTR)path : NULL,
                                desktopControlWindow())) {
        *isError = TRUE;
        return agentDuplicate("Error: the screen could not be captured.");
    }
    if (pendingImage != NULL)
        FreeVec(pendingImage);
    pendingImage = image;
    return agentDuplicate(description);
}

static LONG jsonInteger(struct json_object *object, CONST_STRPTR key,
                        LONG defaultValue) {
    struct json_object *value;
    if (object == NULL || !json_object_object_get_ex(object, key, &value) ||
        value == NULL)
        return defaultValue;
    return (LONG)json_object_get_int(value);
}

static STRPTR toolMouse(struct json_object *arguments, BOOL *isError) {
    UBYTE error[256];
    LONG x = jsonInteger(arguments, "x", -1);
    LONG y = jsonInteger(arguments, "y", -1);
    AgentInputState state;
    BOOL ok;
    hideForDesktop();
    state = desktopBeforeInput(FALSE);
    if (state != AGENT_INPUT_GO)
        return inputRefused(state, isError);
    ok = agentDesktopMouse(jsonString(arguments, "action"),
                           jsonString(arguments, "button"), x, y,
                           jsonInteger(arguments, "to_x", x),
                           jsonInteger(arguments, "to_y", y),
                           desktopControlWindow(), error, sizeof(error));
    desktopAfterInput();
    if (!ok) {
        *isError = TRUE;
        return agentDuplicate(error);
    }
    return agentDuplicate("Done. Take a screenshot to see the result.");
}

static STRPTR toolKeyboard(struct json_object *arguments, BOOL *isError) {
    static const struct {
        CONST_STRPTR name;
        UWORD flag;
    } qualifierNames[] = {{"shift", IEQUALIFIER_LSHIFT},
                          {"ctrl", IEQUALIFIER_CONTROL},
                          {"alt", IEQUALIFIER_LALT},
                          {"lamiga", IEQUALIFIER_LCOMMAND},
                          {"ramiga", IEQUALIFIER_RCOMMAND},
                          {NULL, 0}};
    UBYTE error[256];
    struct json_object *list;
    CONST_STRPTR textUtf8 = jsonString(arguments, "text");
    CONST_STRPTR key = jsonString(arguments, "key");
    STRPTR text = textUtf8[0] != '\0' ? agentToLocal(textUtf8) : NULL;
    UWORD qualifiers = 0;
    ULONG i, j;
    AgentInputState state;
    BOOL ok;

    if (text == NULL && key[0] == '\0') {
        *isError = TRUE;
        return agentDuplicate("Error: give text to type or a key to press.");
    }
    if (json_object_object_get_ex(arguments, "qualifiers", &list) &&
        json_object_is_type(list, json_type_array)) {
        for (i = 0; i < json_object_array_length(list); i++) {
            CONST_STRPTR name =
                json_object_get_string(json_object_array_get_idx(list, i));
            for (j = 0; name != NULL && qualifierNames[j].name != NULL; j++) {
                if (strcasecmp(name, qualifierNames[j].name) == 0)
                    qualifiers |= qualifierNames[j].flag;
            }
        }
    }
    hideForDesktop();
    state = desktopBeforeInput(TRUE);
    if (state != AGENT_INPUT_GO) {
        if (text != NULL)
            FreeVec(text);
        return inputRefused(state, isError);
    }
    ok = agentDesktopKeyboard(text, key, qualifiers,
                              jsonInteger(arguments, "repeat", 1), error,
                              sizeof(error));
    desktopAfterInput();
    if (text != NULL)
        FreeVec(text);
    if (!ok) {
        *isError = TRUE;
        return agentDuplicate(error);
    }
    if (error[0] != '\0')
        return agentDuplicate(error);
    return agentDuplicate("Done. Take a screenshot to see the result.");
}

static STRPTR toolLoadSkill(struct json_object *arguments, BOOL *isError) {
    struct json_object *skill = findByName(skills, jsonString(arguments, "name"));
    struct AgentBuffer buffer = {NULL, 0, 0};
    STRPTR text;
    STRPTR directoryUtf8;
    if (skill == NULL) {
        *isError = TRUE;
        return agentDuplicate("Error: there is no skill with that name.");
    }
    if (strcmp(jsonString(skill, "scope"), "builtin") == 0) {
        const struct AgentBuiltInSkill *builtIn =
            findBuiltInSkill(jsonString(skill, "name"));
        if (builtIn != NULL) {
            agentBufferAppend(&buffer, "This skill is built into AmigaGPT "
                                       "and has no drawer.\n\n");
            agentBufferAppend(&buffer, builtIn->body);
            return bufferTake(&buffer);
        }
    }
    text = readTextFileUtf8(jsonString(skill, "file"));
    if (text == NULL) {
        *isError = TRUE;
        return agentDuplicate("Error: the skill could not be read.");
    }
    directoryUtf8 = agentToUtf8(jsonString(skill, "directory"));
    agentBufferAppend(&buffer, "Skill drawer: ");
    agentBufferAppend(&buffer, directoryUtf8 != NULL ? directoryUtf8 : "");
    agentBufferAppend(&buffer,
                      "\nFiles the skill mentions are inside that drawer; "
                      "read them with read_file when you need them.\n\n");
    agentBufferAppend(&buffer, frontMatterBody(text));
    if (directoryUtf8 != NULL)
        FreeVec(directoryUtf8);
    FreeVec(text);
    return bufferTake(&buffer);
}

/* ------------------------------------------------------------------------
 * Approval
 * ---------------------------------------------------------------------- */

static AgentToolClass toolClassFor(CONST_STRPTR name) {
    const struct AgentToolDefinition *definition = findBuiltInTool(name);
    if (definition != NULL)
        return definition->toolClass;
    return AGENT_TOOL_EXECUTE;
}

/* What an Assign line in a shell command would do to the assign list */
typedef enum {
    ASSIGN_EFFECT_NONE,
    /* "Assign NAME:" with nothing after it. AmigaDOS removes the assign,
     * though it reads like asking where it points. */
    ASSIGN_EFFECT_BARE_REMOVE,
    /* "Assign NAME: REMOVE" or DISMOUNT */
    ASSIGN_EFFECT_REMOVE
} AssignEffect;

/* Copy the next shell argument into out without its quotes
 * @return the text after the argument, or NULL at the end of the line */
static CONST_STRPTR nextShellArgument(CONST_STRPTR p, STRPTR out, ULONG size) {
    ULONG length = 0;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '\0' || *p == '\n' || *p == ';')
        return NULL;
    if (*p == '"') {
        p++;
        while (*p != '\0' && *p != '"' && *p != '\n') {
            if (length + 1 < size)
                out[length++] = *p;
            p++;
        }
        if (*p == '"')
            p++;
    } else {
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n' &&
               *p != ';') {
            if (length + 1 < size)
                out[length++] = *p;
            p++;
        }
    }
    out[length] = '\0';
    return p;
}

/* Look through every line of a shell command for an Assign that removes
 * one. The strongest effect found is returned. */
static AssignEffect shellAssignEffect(CONST_STRPTR command) {
    AssignEffect effect = ASSIGN_EFFECT_NONE;
    CONST_STRPTR line = command;

    while (line != NULL && *line != '\0') {
        UBYTE word[AGENT_PATH_LENGTH];
        CONST_STRPTR p = nextShellArgument(line, word, sizeof(word));
        ULONG length = strlen(word);
        CONST_STRPTR newline = strchr(line, '\n');

        /* Assign, C:Assign or SYS:C/Assign */
        if (p != NULL && length >= 6 &&
            strcasecmp(word + length - 6, "assign") == 0 &&
            (length == 6 || word[length - 7] == ':' ||
             word[length - 7] == '/')) {
            ULONG arguments = 0;
            BOOL lastIsDevice = FALSE;
            while ((p = nextShellArgument(p, word, sizeof(word))) != NULL) {
                length = strlen(word);
                arguments++;
                lastIsDevice = length > 1 && word[length - 1] == ':';
                if (strcasecmp(word, "REMOVE") == 0 ||
                    strcasecmp(word, "DISMOUNT") == 0)
                    effect = ASSIGN_EFFECT_REMOVE;
            }
            if (arguments == 1 && lastIsDevice)
                return ASSIGN_EFFECT_BARE_REMOVE;
        }
        line = newline != NULL ? newline + 1 : NULL;
    }
    return effect;
}

/* The rule that "Always allow" stores for a call. Shell commands are allowed
 * by command name and ARexx by port, so one answer does not unlock both
 * "list" and "delete". */
static void allowRuleFor(CONST_STRPTR name, struct json_object *arguments,
                         STRPTR out, ULONG size) {
    if (strcmp(name, "shell") == 0) {
        CONST_STRPTR command = jsonString(arguments, "command");
        ULONG i = 0;
        ULONG length;
        snprintf(out, size, "shell:");
        length = strlen(out);
        while (*command == ' ')
            command++;
        while (command[i] != '\0' && command[i] != ' ' && command[i] != '\n' &&
               length + i + 1 < size) {
            UBYTE c = (UBYTE)command[i];
            out[length + i] = (c >= 'A' && c <= 'Z') ? (UBYTE)(c + 32) : c;
            i++;
        }
        out[length + i] = '\0';
        /* Allowing host-shell or host-run once must not allow every host
         * command, so the host command's own name is part of the rule */
        if (strcmp(out, "shell:host-shell") == 0 ||
            strcmp(out, "shell:host-run") == 0 ||
            strcmp(out, "shell:c:host-shell") == 0 ||
            strcmp(out, "shell:c:host-run") == 0) {
            command += i;
            while (*command == ' ' || *command == '"')
                command++;
            length = strlen(out);
            if (length + 2 < size) {
                out[length++] = ' ';
                for (i = 0; command[i] != '\0' && command[i] != ' ' &&
                            command[i] != '"' && length + i + 1 < size;
                     i++)
                    out[length + i] = command[i];
                out[length + i] = '\0';
            }
        }
    } else if (strcmp(name, "host_command") == 0) {
        CONST_STRPTR command = jsonString(arguments, "command");
        ULONG i = 0;
        ULONG length;
        snprintf(out, size, "host:");
        length = strlen(out);
        while (*command == ' ')
            command++;
        while (command[i] != '\0' && command[i] != ' ' && command[i] != '\n' &&
               length + i + 1 < size) {
            out[length + i] = command[i];
            i++;
        }
        out[length + i] = '\0';
    } else if (strcmp(name, "arexx") == 0) {
        snprintf(out, size, "arexx:%s", jsonString(arguments, "port"));
    } else {
        strncpy(out, name, size - 1);
        out[size - 1] = '\0';
    }
}

static struct json_object *allowRules(BOOL create) {
    struct json_object *owner = activeProjectObject();
    struct json_object *rules;
    if (owner == NULL)
        owner = settings;
    if (owner == NULL)
        return NULL;
    if (!json_object_object_get_ex(owner, "allow", &rules) ||
        !json_object_is_type(rules, json_type_array)) {
        if (!create)
            return NULL;
        rules = json_object_new_array();
        json_object_object_add(owner, "allow", rules);
    }
    return rules;
}

static BOOL ruleAllows(CONST_STRPTR rule) {
    struct json_object *rules = allowRules(FALSE);
    ULONG count = rules != NULL ? (ULONG)json_object_array_length(rules) : 0;
    ULONG i;
    for (i = 0; i < count; i++) {
        CONST_STRPTR existing =
            json_object_get_string(json_object_array_get_idx(rules, i));
        if (existing != NULL && strcmp(existing, rule) == 0)
            return TRUE;
    }
    return FALSE;
}

/* A one line description of a call for the transcript and the requester */
static STRPTR describeCall(CONST_STRPTR name, struct json_object *arguments) {
    struct AgentBuffer buffer = {NULL, 0, 0};
    CONST_STRPTR detail = "";
    if (strcmp(name, "shell") == 0)
        detail = jsonString(arguments, "command");
    else if (strcmp(name, "arexx") == 0) {
        agentBufferAppend(&buffer, jsonString(arguments, "port"));
        agentBufferAppend(&buffer, ": ");
        detail = jsonString(arguments, "command");
    } else if (strcmp(name, "load_skill") == 0)
        detail = jsonString(arguments, "name");
    else if (strcmp(name, "run_subagent") == 0)
        detail = jsonString(arguments, "agent");
    else if (strcmp(name, "search_files") == 0)
        detail = jsonString(arguments, "pattern");
    else if (strcmp(name, "fetch_url") == 0 ||
             strcmp(name, "download_file") == 0)
        detail = jsonString(arguments, "url");
    else if (strcmp(name, "generate_image") == 0)
        detail = jsonString(arguments, "prompt");
    else if (strcmp(name, "host_command") == 0)
        detail = jsonString(arguments, "command");
    else if (strcmp(name, "mouse") == 0 || strcmp(name, "keyboard") == 0)
        detail = arguments != NULL
                     ? json_object_to_json_string_ext(
                           arguments, JSON_C_TO_STRING_PLAIN |
                                          JSON_C_TO_STRING_NOSLASHESCAPE)
                     : "";
    else if (findBuiltInTool(name) != NULL)
        detail = jsonString(arguments, "path");
    else if (arguments != NULL)
        detail = json_object_to_json_string_ext(
            arguments, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    agentBufferAppend(&buffer, detail);
    if (buffer.length > 400) {
        ULONG cut = 400;
        while (cut > 0 && ((UBYTE)buffer.data[cut] & 0xC0) == 0x80)
            cut--;
        buffer.data[cut] = '\0';
        buffer.length = cut;
        agentBufferAppend(&buffer, "...");
    }
    return bufferTake(&buffer);
}

/**
 * Decide whether a call may run, asking the user when the approval mode
 * says so
 * @return TRUE if the call may run
 **/
static BOOL approveCall(CONST_STRPTR name, struct json_object *arguments) {
    AgentToolClass toolClass = toolClassFor(name);
    AgentApprovalMode mode = agentGetApprovalMode();
    UBYTE rule[160];
    struct AgentBuffer body = {NULL, 0, 0};
    STRPTR description;
    STRPTR descriptionLocal;
    STRPTR message;
    ULONG messageSize;
    CONST_STRPTR p;
    LONG answer;
    /* Removing an assign can cut off a library or AmigaGPT's own
     * certificates, so it is always asked about, even in full auto and
     * when "assign" was allowed before, and the answer is not remembered */
    BOOL alwaysAsk = strcmp(name, "shell") == 0 &&
                     shellAssignEffect(jsonString(arguments, "command")) !=
                         ASSIGN_EFFECT_NONE;

    if (mode == AGENT_APPROVAL_READ_ONLY && toolClass != AGENT_TOOL_SAFE)
        return FALSE;
    if (!alwaysAsk) {
        if (toolClass == AGENT_TOOL_SAFE || mode == AGENT_APPROVAL_FULL_AUTO)
            return TRUE;
        if (mode == AGENT_APPROVAL_ACCEPT_EDITS &&
            toolClass == AGENT_TOOL_EDIT)
            return TRUE;
    }
    allowRuleFor(name, arguments, rule, sizeof(rule));
    if (!alwaysAsk && ruleAllows(rule))
        return TRUE;

    /* The question has to be seen, so the windows come back for it */
    showAfterDesktop();
    description = describeCall(name, arguments);
    descriptionLocal = agentToLocal(description);
    messageSize = strlen(STRING_AGENT_CONFIRM_BODY) + strlen(name) +
                  (descriptionLocal != NULL ? strlen(descriptionLocal) : 0) + 16;
    message = AllocVec(messageSize, MEMF_ANY | MEMF_CLEAR);
    if (message != NULL)
        snprintf(message, messageSize, STRING_AGENT_CONFIRM_BODY, name,
                 descriptionLocal != NULL ? descriptionLocal : "");
    /* The requester treats its text as a format string */
    for (p = message != NULL ? message : ""; *p != '\0'; p++) {
        if (*p == '%')
            agentBufferAppend(&body, "%");
        agentBufferAppendLength(&body, p, 1);
    }
    answer = MUI_Request(app, requesterWindow,
#ifdef __MORPHOS__
                         NULL,
#else
                         MUIV_Requester_Image_Warning,
#endif
                         STRING_AGENT_CONFIRM_TITLE,
                         STRING_AGENT_CONFIRM_BUTTONS,
                         body.data != NULL ? body.data : (STRPTR) "", TAG_DONE);
    agentBufferFree(&body);
    if (message != NULL)
        FreeVec(message);
    if (descriptionLocal != NULL)
        FreeVec(descriptionLocal);
    if (description != NULL)
        FreeVec(description);

    if (answer == 2 && alwaysAsk)
        return TRUE;
    if (answer == 2) {
        struct json_object *rules = allowRules(TRUE);
        if (rules != NULL) {
            json_object_array_add(rules, json_object_new_string(rule));
            saveSettings();
        }
        return TRUE;
    }
    return answer == 1;
}

/* ------------------------------------------------------------------------
 * The loop
 * ---------------------------------------------------------------------- */

static STRPTR runLoop(struct json_object *items, CONST_STRPTR system,
                      struct json_object *tools, CONST_STRPTR model,
                      BOOL isSubagent, AgentOutputFunc output, BOOL *okOut);

/* The tool calls a subagent made, collected so they can be saved with the
 * run_subagent result and shown again when the session is reopened */
static struct json_object *subagentSteps = NULL;

/**
 * Keep something that happened outside the conversation with the model,
 * such as a failed request, in the session so it can be read back. The
 * providers' request builders skip items of this type.
 **/
static void addNote(struct json_object *items, CONST_STRPTR kind,
                    CONST_STRPTR text) {
    struct json_object *note;
    if (items == NULL || text == NULL || text[0] == '\0')
        return;
    note = json_object_new_object();
    json_object_object_add(note, "type", json_object_new_string("note"));
    json_object_object_add(note, "kind", json_object_new_string(kind));
    json_object_object_add(note, "text", json_object_new_string(text));
    json_object_array_add(items, note);
}

/* One line for a tool call: "> name detail" */
static STRPTR toolCallLine(CONST_STRPTR name, struct json_object *arguments,
                           BOOL nested) {
    struct AgentBuffer line = {NULL, 0, 0};
    STRPTR description = describeCall(name, arguments);
    agentBufferAppend(&line, nested ? "    > " : "> ");
    agentBufferAppend(&line, name);
    if (description != NULL && description[0] != '\0') {
        agentBufferAppend(&line, " ");
        agentBufferAppend(&line, description);
    }
    if (description != NULL)
        FreeVec(description);
    return bufferTake(&line);
}

static STRPTR toolRunSubagent(struct json_object *arguments,
                              AgentOutputFunc output, BOOL *isError) {
    CONST_STRPTR agentName = jsonString(arguments, "agent");
    CONST_STRPTR prompt = jsonString(arguments, "prompt");
    struct json_object *subagent = findByName(subagents, agentName);
    struct json_object *outerInstructionsSeen;
    struct json_object *items;
    struct json_object *item;
    struct json_object *tools;
    CONST_STRPTR model;
    STRPTR system;
    STRPTR report;
    BOOL ok = FALSE;

    if (subagent == NULL && strcasecmp(agentName, "general") != 0 &&
        agentName[0] != '\0') {
        *isError = TRUE;
        return agentDuplicate("Error: there is no subagent with that name.");
    }
    if (prompt[0] == '\0') {
        *isError = TRUE;
        return agentDuplicate("Error: prompt is empty.");
    }

    items = json_object_new_array();
    item = json_object_new_object();
    json_object_object_add(item, "type", json_object_new_string("user"));
    json_object_object_add(item, "text", json_object_new_string(prompt));
    json_object_array_add(items, item);

    /* The subagent has not seen the instruction files the main agent was
     * given along the way */
    outerInstructionsSeen = instructionsSeen;
    instructionsSeen = NULL;
    {
        /* The general subagent has no file of its own */
        struct json_object *general =
            subagent == NULL ? json_object_new_object() : NULL;
        system = buildSystemPrompt(subagent != NULL ? subagent : general);
        if (general != NULL)
            json_object_put(general);
    }
    tools = buildTools(FALSE, jsonString(subagent, "tools"));
    model = jsonString(subagent, "model");
    if (model[0] == '\0')
        model = agentEffectiveModel();

    if (subagentSteps != NULL)
        json_object_put(subagentSteps);
    subagentSteps = json_object_new_array();
    report = runLoop(items, system, tools, model, TRUE, output, &ok);
    forgetSeenInstructions();
    instructionsSeen = outerInstructionsSeen;
    json_object_put(tools);
    json_object_put(items);
    if (system != NULL)
        FreeVec(system);
    if (!ok)
        *isError = TRUE;
    if (report == NULL || report[0] == '\0') {
        if (report != NULL)
            FreeVec(report);
        return agentDuplicate("The subagent returned no report.");
    }
    return report;
}

static STRPTR executeCall(CONST_STRPTR name, struct json_object *arguments,
                          BOOL isSubagent, AgentOutputFunc output,
                          BOOL *isError) {
    *isError = FALSE;
    if (strcmp(name, "shell") == 0 &&
        shellAssignEffect(jsonString(arguments, "command")) ==
            ASSIGN_EFFECT_BARE_REMOVE) {
        *isError = TRUE;
        return agentDuplicate(
            "Refused: \"Assign NAME:\" with nothing after the name REMOVES "
            "the assign in AmigaDOS, it does not show it. To see where an "
            "assign points use \"Assign\" alone (it lists every assign) or "
            "\"Assign NAME: EXISTS\". If you really mean to remove it, say so "
            "to the user and use \"Assign NAME: REMOVE\".");
    }
    if (!approveCall(name, arguments)) {
        *isError = TRUE;
        return agentDuplicate(agentGetApprovalMode() == AGENT_APPROVAL_READ_ONLY
                                  ? "Refused: read-only mode is on, so this "
                                    "tool cannot run."
                                  : "The user refused this action.");
    }
    if (agentMcpOwnsTool(name))
        return agentMcpCall(name, arguments, isError);
    if (strcmp(name, "shell") == 0) {
        CONST_STRPTR command = jsonString(arguments, "command");
        if (command[0] == '\0') {
            *isError = TRUE;
            return agentDuplicate("Error: command is empty.");
        }
        return runShellInProject(command, isError);
    }
    if (strcmp(name, "read_file") == 0)
        return toolReadFile(arguments, isError);
    if (strcmp(name, "write_file") == 0)
        return toolWriteFile(arguments, isError);
    if (strcmp(name, "edit_file") == 0)
        return toolEditFile(arguments, isError);
    if (strcmp(name, "list_directory") == 0)
        return toolListDirectory(arguments, isError);
    if (strcmp(name, "search_files") == 0)
        return toolSearchFiles(arguments, isError);
    if (strcmp(name, "identify_file") == 0)
        return toolIdentifyFile(arguments, isError);
    if (strcmp(name, "fetch_url") == 0)
        return toolFetchUrl(arguments, isError);
    if (strcmp(name, "download_file") == 0)
        return toolDownloadFile(arguments, isError);
    if (strcmp(name, "run_installer") == 0)
        return toolRunInstaller(arguments, isError);
    if (strcmp(name, "generate_image") == 0)
        return toolGenerateImage(arguments, isError);
    if (strcmp(name, "screenshot") == 0)
        return toolScreenshot(arguments, isError);
    if (strcmp(name, "mouse") == 0)
        return toolMouse(arguments, isError);
    if (strcmp(name, "keyboard") == 0)
        return toolKeyboard(arguments, isError);
    if (strcmp(name, "host_command") == 0)
        return toolHostCommand(arguments, isError);
    if (strcmp(name, "list_arexx_ports") == 0)
        return toolListArexxPorts(isError);
    if (strcmp(name, "arexx") == 0)
        return toolArexx(arguments, isError);
    if (strcmp(name, "load_skill") == 0)
        return toolLoadSkill(arguments, isError);
    if (strcmp(name, "run_subagent") == 0 && !isSubagent)
        return toolRunSubagent(arguments, output, isError);
    *isError = TRUE;
    return agentDuplicate("Error: there is no tool with that name.");
}

/* Whether a path names a SKILL.md file */
static BOOL isSkillFile(CONST_STRPTR path) {
    return strcasecmp(FilePart((STRPTR)path), "SKILL.md") == 0;
}

/**
 * What follows a tool call that worked with a path: the instruction files
 * of the drawers on the way to it, and a fresh skill list after a skill was
 * written, so it can be loaded at once
 **/
static STRPTR afterToolCall(CONST_STRPTR name, struct json_object *arguments,
                            STRPTR result, BOOL isError) {
    static CONST_STRPTR fileTools[] = {"read_file", "write_file", "edit_file",
                                       "identify_file", NULL};
    static CONST_STRPTR drawerTools[] = {"list_directory", "search_files",
                                         NULL};
    UBYTE path[AGENT_PATH_LENGTH];
    BOOL isDirectory = FALSE;
    BOOL known = FALSE;
    ULONG i;
    for (i = 0; fileTools[i] != NULL && !known; i++)
        known = strcmp(name, fileTools[i]) == 0;
    for (i = 0; drawerTools[i] != NULL && !known; i++)
        known = isDirectory = strcmp(name, drawerTools[i]) == 0;
    if (!known)
        return result;
    resolvePath(jsonString(arguments, "path"), path, sizeof(path));
    if (!isError &&
        (strcmp(name, "write_file") == 0 || strcmp(name, "edit_file") == 0) &&
        isSkillFile(path))
        loadSkillCatalog();
    return addNearbyInstructions(result, path, isDirectory);
}

/* Take the pictures out of a history, or out of a list of tool results */
static void removeImages(struct json_object *array) {
    ULONG i, j;
    for (i = 0; array != NULL && i < json_object_array_length(array); i++) {
        struct json_object *entry = json_object_array_get_idx(array, i);
        struct json_object *results;
        json_object_object_del(entry, "image");
        if (!json_object_object_get_ex(entry, "results", &results) ||
            !json_object_is_type(results, json_type_array))
            continue;
        for (j = 0; j < json_object_array_length(results); j++)
            json_object_object_del(json_object_array_get_idx(results, j),
                                   "image");
    }
}

/* The size of the pictures in a history, which is not counted against the
 * limit on its text */
static ULONG imageBytes(struct json_object *items) {
    ULONG total = 0;
    ULONG i, j;
    for (i = 0; i < json_object_array_length(items); i++) {
        struct json_object *results;
        if (!json_object_object_get_ex(json_object_array_get_idx(items, i),
                                       "results", &results) ||
            !json_object_is_type(results, json_type_array))
            continue;
        for (j = 0; j < json_object_array_length(results); j++) {
            struct json_object *image;
            if (json_object_object_get_ex(
                    json_object_array_get_idx(results, j), "image", &image))
                total += strlen(jsonString(image, "data"));
        }
    }
    return total;
}

/* Drop the oldest turns once the history is too big to keep sending */
static void trimHistory(struct json_object *items) {
    while (json_object_array_length(items) > 2) {
        CONST_STRPTR text =
            json_object_to_json_string_ext(items, JSON_C_TO_STRING_PLAIN);
        ULONG count = (ULONG)json_object_array_length(items);
        ULONG next = 1;
        if (text == NULL ||
            strlen(text) <= AGENT_MAX_HISTORY_BYTES + imageBytes(items))
            return;
        /* Remove a whole turn so no tool result is left without its call */
        while (next < count &&
               strcmp(jsonString(json_object_array_get_idx(items, next),
                                 "type"),
                      "user") != 0)
            next++;
        if (next >= count)
            return;
        json_object_array_del_idx(items, 0, next);
    }
}

static STRPTR runLoop(struct json_object *items, CONST_STRPTR system,
                      struct json_object *tools, CONST_STRPTR model,
                      BOOL isSubagent, AgentOutputFunc output, BOOL *okOut) {
    struct ChatRequestSettings chatSettings;
    STRPTR finalText = NULL;

    *okOut = FALSE;

    /* There is no step limit: the agent works until it has an answer, a
     * request fails or the user stops it */
    for (;;) {
        struct json_object *assistant;
        struct json_object *calls = NULL;
        struct json_object *results;
        struct json_object *toolItem;
        STRPTR error = NULL;
        BOOL paused = FALSE;
        CONST_STRPTR text;
        ULONG callCount;
        ULONG i;

        if (isRequestCancelled())
            return finalText;
        trimHistory(items);
        updateStatusBar(STRING_AGENT_WORKING, yellowPen);
        configGetActiveChatRequestSettings(&chatSettings);
        assistant = agentApiSend(&chatSettings, model, system, items, tools,
                                 agentGetEffort(), &paused, &error);
        if (assistant == NULL) {
            if (!isRequestCancelled()) {
                struct AgentBuffer message = {NULL, 0, 0};
                STRPTR reason = agentToUtf8(takeSuppressedError());
                agentBufferAppend(&message,
                                  error != NULL ? error : "The request failed.");
                if (reason != NULL && reason[0] != '\0') {
                    agentBufferAppend(&message, "\n");
                    agentBufferAppend(&message, reason);
                }
                if (reason != NULL)
                    FreeVec(reason);
                if (output != NULL)
                    output(AGENT_OUTPUT_ERROR, message.data);
                if (!isSubagent)
                    addNote(items, "error", message.data);
                agentBufferFree(&message);
            }
            if (error != NULL)
                FreeVec(error);
            return finalText;
        }
        json_object_array_add(items, assistant);

        if (output != NULL && !isSubagent &&
            jsonString(assistant, "reasoning")[0] != '\0')
            output(AGENT_OUTPUT_REASONING, jsonString(assistant, "reasoning"));
        text = jsonString(assistant, "text");
        if (text[0] != '\0') {
            if (finalText != NULL)
                FreeVec(finalText);
            finalText = agentDuplicate(text);
            if (output != NULL && !isSubagent)
                output(AGENT_OUTPUT_REPLY, text);
            if (!isSubagent)
                desktopActivity(text);
        }

        if (!json_object_object_get_ex(assistant, "calls", &calls))
            calls = NULL;
        callCount = calls != NULL ? (ULONG)json_object_array_length(calls) : 0;
        if (callCount == 0) {
            if (paused)
                continue;
            /* The user wrote to the agent while it was finishing: that is
             * the next turn, so it carries on */
            if (!isSubagent && !isRequestCancelled()) {
                STRPTR message = takeUserMessage();
                if (message != NULL) {
                    struct json_object *user = json_object_new_object();
                    json_object_object_add(user, "type",
                                           json_object_new_string("user"));
                    json_object_object_add(user, "text",
                                           json_object_new_string(message));
                    json_object_array_add(items, user);
                    if (output != NULL)
                        output(AGENT_OUTPUT_USER, message);
                    FreeVec(message);
                    saveSession();
                    continue;
                }
            }
            *okOut = TRUE;
            return finalText;
        }

        results = json_object_new_array();
        for (i = 0; i < callCount; i++) {
            struct json_object *call = json_object_array_get_idx(calls, i);
            struct json_object *arguments = NULL;
            struct json_object *result = json_object_new_object();
            CONST_STRPTR name = jsonString(call, "name");
            BOOL isError = FALSE;
            STRPTR toolOutput;

            json_object_object_get_ex(call, "args", &arguments);
            {
                STRPTR line = toolCallLine(name, arguments, isSubagent);
                if (output != NULL && line != NULL)
                    output(AGENT_OUTPUT_TOOL, line);
                desktopActivity(line);
                if (isSubagent && subagentSteps != NULL && line != NULL)
                    json_object_array_add(subagentSteps,
                                          json_object_new_string(line));
                if (line != NULL)
                    FreeVec(line);
            }
            {
                UBYTE status[160];
                snprintf(status, sizeof(status), STRING_AGENT_RUNNING_TOOL,
                         name);
                updateStatusBar(status, yellowPen);
            }

            if (isRequestCancelled()) {
                toolOutput = agentDuplicate("The user stopped the agent.");
            } else {
                takeSuppressedError();
                toolOutput = afterToolCall(
                    name, arguments,
                    limitToolOutput(executeCall(name, arguments, isSubagent,
                                                output, &isError)),
                    isError);
                /* Say why, when the program reported a reason of its own */
                if (isError) {
                    STRPTR reason = agentToUtf8(takeSuppressedError());
                    if (reason != NULL && reason[0] != '\0') {
                        struct AgentBuffer withReason = {NULL, 0, 0};
                        agentBufferAppend(&withReason,
                                          toolOutput != NULL ? toolOutput : "");
                        agentBufferAppend(&withReason, "\nReason: ");
                        agentBufferAppend(&withReason, reason);
                        if (toolOutput != NULL)
                            FreeVec(toolOutput);
                        toolOutput = bufferTake(&withReason);
                    }
                    if (reason != NULL)
                        FreeVec(reason);
                }
            }

            json_object_object_add(result, "id",
                                   json_object_new_string(jsonString(call, "id")));
            json_object_object_add(result, "name", json_object_new_string(name));
            json_object_object_add(
                result, "output",
                json_object_new_string(toolOutput != NULL ? toolOutput : ""));
            json_object_object_add(result, "isError",
                                   json_object_new_boolean(isError));
            if (strcmp(name, "run_subagent") == 0 && subagentSteps != NULL) {
                json_object_object_add(result, "steps", subagentSteps);
                subagentSteps = NULL;
            }
            if (pendingImage != NULL) {
                struct json_object *image = json_object_new_object();
                /* Pictures are large, so only the newest one is kept */
                removeImages(items);
                removeImages(results);
                json_object_object_add(image, "mime",
                                       json_object_new_string("image/png"));
                json_object_object_add(image, "data",
                                       json_object_new_string(pendingImage));
                json_object_object_add(result, "image", image);
                FreeVec(pendingImage);
                pendingImage = NULL;
            }
            json_object_array_add(results, result);
            if (toolOutput != NULL)
                FreeVec(toolOutput);
        }
        toolItem = json_object_new_object();
        json_object_object_add(toolItem, "type", json_object_new_string("tool"));
        /* A message the user wrote meanwhile goes to the model with the
         * results, since a turn of its own would break the tool exchange in
         * some of the wire formats */
        if (!isSubagent && callCount > 0 && !isRequestCancelled()) {
            STRPTR message = takeUserMessage();
            if (message != NULL) {
                struct json_object *last =
                    json_object_array_get_idx(results, callCount - 1);
                struct AgentBuffer withMessage = {NULL, 0, 0};
                agentBufferAppend(&withMessage, jsonString(last, "output"));
                agentBufferAppend(&withMessage,
                                  "\n\nThe user sent you this message while "
                                  "you were working:\n");
                agentBufferAppend(&withMessage, message);
                json_object_object_add(
                    last, "output",
                    json_object_new_string(withMessage.data != NULL
                                               ? withMessage.data
                                               : ""));
                agentBufferFree(&withMessage);
                json_object_object_add(toolItem, "message",
                                       json_object_new_string(message));
                if (output != NULL)
                    output(AGENT_OUTPUT_USER, message);
                FreeVec(message);
            }
        }
        json_object_object_add(toolItem, "results", results);
        json_object_array_add(items, toolItem);
        /* A long task is kept on disk as it goes, not only at the end */
        if (!isSubagent)
            saveSession();
    }
}

/* ------------------------------------------------------------------------
 * Session
 * ---------------------------------------------------------------------- */

#define AGENT_SESSION_TITLE_MAX 60

static struct json_object *sessionIndexArray(void) {
    if (sessionIndex == NULL ||
        !json_object_is_type(sessionIndex, json_type_array)) {
        if (sessionIndex != NULL)
            json_object_put(sessionIndex);
        sessionIndex = json_object_new_array();
    }
    return sessionIndex;
}

static void saveSessionIndex(void) {
    CONST_STRPTR text = json_object_to_json_string_ext(
        sessionIndexArray(), JSON_C_TO_STRING_PRETTY);
    if (text != NULL)
        agentWriteFile(AGENT_SESSION_INDEX_PATH, text, strlen(text));
}

static void sessionFilePath(STRPTR buffer, ULONG size, CONST_STRPTR id) {
    UBYTE name[48];
    snprintf(name, sizeof(name), "%s.json", id);
    joinPath(buffer, size, AGENT_SESSIONS_DIR, name);
}

/* @return the index of the session with this id, or -1 */
static LONG findSession(CONST_STRPTR id) {
    struct json_object *index = sessionIndexArray();
    ULONG count = (ULONG)json_object_array_length(index);
    ULONG i;
    if (id == NULL || id[0] == '\0')
        return -1;
    for (i = 0; i < count; i++) {
        if (strcmp(jsonString(json_object_array_get_idx(index, i), "id"),
                   id) == 0)
            return (LONG)i;
    }
    return -1;
}

static void setCurrentSessionId(CONST_STRPTR id) {
    strncpy(currentSessionId, id != NULL ? id : "",
            sizeof(currentSessionId) - 1);
    currentSessionId[sizeof(currentSessionId) - 1] = '\0';
    if (settings != NULL) {
        json_object_object_add(settings, "currentSession",
                               json_object_new_string(currentSessionId));
        saveSettings();
    }
}

/* Seconds since 1 January 1978 */
static ULONG secondsNow(void) {
    struct DateStamp now;
    DateStamp(&now);
    return (ULONG)now.ds_Days * 86400 + (ULONG)now.ds_Minute * 60 +
           (ULONG)now.ds_Tick / TICKS_PER_SECOND;
}

/* Name a session after the first line of its first prompt */
static void makeSessionTitle(CONST_STRPTR prompt, STRPTR title, ULONG size) {
    ULONG length = 0;
    BOOL shortened = FALSE;
    while (*prompt == ' ' || *prompt == '\t' || *prompt == '\r' ||
           *prompt == '\n')
        prompt++;
    while (prompt[length] != '\0' && prompt[length] != '\n' &&
           prompt[length] != '\r')
        length++;
    if (length > AGENT_SESSION_TITLE_MAX) {
        length = AGENT_SESSION_TITLE_MAX;
        /* Do not cut a UTF-8 character in half */
        while (length > 0 && ((UBYTE)prompt[length] & 0xC0) == 0x80)
            length--;
        shortened = TRUE;
    }
    while (length > 0 && (prompt[length - 1] == ' ' ||
                          prompt[length - 1] == '\t'))
        length--;
    if (length + 4 > size)
        length = size > 4 ? size - 4 : 0;
    memcpy(title, prompt, length);
    title[length] = '\0';
    if (shortened)
        strcat(title, "...");
}

/* Read the history of a saved session. Never NULL */
static struct json_object *readSessionHistory(CONST_STRPTR id) {
    UBYTE path[AGENT_PATH_LENGTH];
    struct json_object *items = NULL;
    STRPTR text;
    sessionFilePath(path, sizeof(path), id);
    text = agentReadFile(path, NULL);
    if (text != NULL) {
        items = json_tokener_parse(text);
        FreeVec(text);
    }
    if (items == NULL || !json_object_is_type(items, json_type_array)) {
        if (items != NULL)
            json_object_put(items);
        items = json_object_new_array();
    }
    return items;
}

/* Give the current session an id and a place in the list. Called with its
 * first prompt, in UTF-8 */
static void beginSession(CONST_STRPTR prompt) {
    struct json_object *entry;
    UBYTE id[sizeof(currentSessionId)];
    UBYTE title[AGENT_SESSION_TITLE_MAX + 8];
    UBYTE path[AGENT_PATH_LENGTH];
    ULONG now = secondsNow();
    ULONG suffix = 0;

    if (findSession(currentSessionId) >= 0)
        return;
    do {
        if (suffix == 0)
            snprintf(id, sizeof(id), "%lu", (unsigned long)now);
        else
            snprintf(id, sizeof(id), "%lu-%lu", (unsigned long)now,
                     (unsigned long)suffix);
        suffix++;
        sessionFilePath(path, sizeof(path), id);
    } while (findSession(id) >= 0 || pathExists(path));

    makeSessionTitle(prompt, title, sizeof(title));
    entry = json_object_new_object();
    json_object_object_add(entry, "id", json_object_new_string(id));
    json_object_object_add(entry, "title", json_object_new_string(title));
    json_object_object_add(entry, "project",
                           json_object_new_string(activeProjectPath()));
    json_object_object_add(entry, "created", json_object_new_int64(now));
    json_object_object_add(entry, "updated", json_object_new_int64(now));
    json_object_array_insert_idx(sessionIndexArray(), 0, entry);
    saveSessionIndex();
    setCurrentSessionId(id);
}

/* Write the current session and move it to the top of the list */
static void saveSession(void) {
    struct json_object *index = sessionIndexArray();
    struct json_object *entry;
    UBYTE path[AGENT_PATH_LENGTH];
    CONST_STRPTR text;
    LONG position;

    if (history == NULL || json_object_array_length(history) == 0)
        return;
    position = findSession(currentSessionId);
    if (position < 0)
        return;
    sessionFilePath(path, sizeof(path), currentSessionId);
    text = json_object_to_json_string_ext(history, JSON_C_TO_STRING_PLAIN);
    if (text != NULL)
        agentWriteFile(path, text, strlen(text));

    entry = json_object_array_get_idx(index, position);
    json_object_object_add(entry, "updated",
                           json_object_new_int64(secondsNow()));
    json_object_object_add(entry, "project",
                           json_object_new_string(activeProjectPath()));
    if (position > 0) {
        /* Hold on to the entry while it moves */
        json_object_get(entry);
        json_object_array_del_idx(index, position, 1);
        json_object_array_insert_idx(index, 0, entry);
    }
    saveSessionIndex();
}

void agentNewSession(void) {
    saveSession();
    forgetSeenInstructions();
    if (history != NULL)
        json_object_put(history);
    history = json_object_new_array();
    setCurrentSessionId("");
    sessionSerial++;
}

ULONG agentSessionCount(void) {
    return (ULONG)json_object_array_length(sessionIndexArray());
}

CONST_STRPTR agentSessionTitle(ULONG index) {
    return jsonString(json_object_array_get_idx(sessionIndexArray(), index),
                      "title");
}

CONST_STRPTR agentSessionProjectPath(ULONG index) {
    return jsonString(json_object_array_get_idx(sessionIndexArray(), index),
                      "project");
}

LONG agentCurrentSession(void) { return findSession(currentSessionId); }

ULONG agentSessionSerial(void) { return sessionSerial; }

static BOOL loadSession(ULONG index) {
    struct json_object *entry =
        json_object_array_get_idx(sessionIndexArray(), index);
    struct json_object *loaded;
    UBYTE id[sizeof(currentSessionId)];
    UBYTE project[AGENT_PATH_LENGTH];
    LONG projectIndex = -1;
    ULONG count = agentProjectCount();
    ULONG i;

    if (entry == NULL)
        return FALSE;
    strncpy(id, jsonString(entry, "id"), sizeof(id) - 1);
    id[sizeof(id) - 1] = '\0';
    strncpy(project, jsonString(entry, "project"), sizeof(project) - 1);
    project[sizeof(project) - 1] = '\0';
    if (id[0] == '\0')
        return FALSE;
    if (strcmp(id, currentSessionId) == 0)
        return TRUE;

    loaded = readSessionHistory(id);
    for (i = 0; i < count && project[0] != '\0'; i++) {
        if (strcasecmp(agentProjectPath(i), project) == 0)
            projectIndex = (LONG)i;
    }
    /* Put the current session away, then switch to the session's project
     * while the history is empty so no further session is started */
    agentNewSession();
    agentSetActiveProject(projectIndex);
    json_object_put(history);
    history = loaded;
    setCurrentSessionId(id);
    sessionSerial++;
    return TRUE;
}

/* A session cannot be swapped out from under a running task */
BOOL agentLoadSession(ULONG index) {
    return agentRunning ? FALSE : loadSession(index);
}

void agentDeleteSession(ULONG index) {
    struct json_object *entry =
        json_object_array_get_idx(sessionIndexArray(), index);
    UBYTE path[AGENT_PATH_LENGTH];
    CONST_STRPTR id;

    if (entry == NULL || agentRunning)
        return;
    id = jsonString(entry, "id");
    if (id[0] != '\0') {
        sessionFilePath(path, sizeof(path), id);
        deleteDiskObject(path);
    }
    if (strcmp(id, currentSessionId) == 0) {
        /* Forget it without saving it again */
        forgetSeenInstructions();
        if (history != NULL)
            json_object_put(history);
        history = json_object_new_array();
        setCurrentSessionId("");
        sessionSerial++;
    }
    json_object_array_del_idx(sessionIndexArray(), index, 1);
    saveSessionIndex();
}

void agentRenderSession(AgentOutputFunc output) {
    ULONG count;
    ULONG i, j, k;
    if (history == NULL || output == NULL)
        return;
    count = (ULONG)json_object_array_length(history);
    for (i = 0; i < count; i++) {
        struct json_object *item = json_object_array_get_idx(history, i);
        CONST_STRPTR type = jsonString(item, "type");
        if (strcmp(type, "user") == 0) {
            CONST_STRPTR typed = jsonString(item, "typed");
            output(AGENT_OUTPUT_USER,
                   typed[0] != '\0' ? typed : jsonString(item, "text"));
        } else if (strcmp(type, "assistant") == 0) {
            struct json_object *calls;
            CONST_STRPTR reasoning = jsonString(item, "reasoning");
            CONST_STRPTR text = jsonString(item, "text");
            if (reasoning[0] != '\0')
                output(AGENT_OUTPUT_REASONING, reasoning);
            if (text[0] != '\0')
                output(AGENT_OUTPUT_REPLY, text);
            if (!json_object_object_get_ex(item, "calls", &calls) ||
                !json_object_is_type(calls, json_type_array))
                continue;
            for (j = 0; j < json_object_array_length(calls); j++) {
                struct json_object *call = json_object_array_get_idx(calls, j);
                struct json_object *arguments = NULL;
                STRPTR line;
                json_object_object_get_ex(call, "args", &arguments);
                line = toolCallLine(jsonString(call, "name"), arguments, FALSE);
                if (line != NULL) {
                    output(AGENT_OUTPUT_TOOL, line);
                    FreeVec(line);
                }
            }
        } else if (strcmp(type, "tool") == 0) {
            /* What a subagent did is shown under the call that started it */
            struct json_object *results;
            if (!json_object_object_get_ex(item, "results", &results) ||
                !json_object_is_type(results, json_type_array))
                continue;
            for (j = 0; j < json_object_array_length(results); j++) {
                struct json_object *steps;
                if (!json_object_object_get_ex(
                        json_object_array_get_idx(results, j), "steps",
                        &steps) ||
                    !json_object_is_type(steps, json_type_array))
                    continue;
                for (k = 0; k < json_object_array_length(steps); k++) {
                    CONST_STRPTR step = json_object_get_string(
                        json_object_array_get_idx(steps, k));
                    if (step != NULL)
                        output(AGENT_OUTPUT_TOOL, step);
                }
            }
            /* What the user wrote in the control window meanwhile */
            if (jsonString(item, "message")[0] != '\0')
                output(AGENT_OUTPUT_USER, jsonString(item, "message"));
        } else if (strcmp(type, "note") == 0) {
            output(strcmp(jsonString(item, "kind"), "error") == 0
                       ? AGENT_OUTPUT_ERROR
                       : AGENT_OUTPUT_INFO,
                   jsonString(item, "text"));
        }
    }
}

/* ------------------------------------------------------------------------
 * Skill import
 * ---------------------------------------------------------------------- */

struct CopyScan {
    CONST_STRPTR source;
    CONST_STRPTR destination;
    ULONG depth;
};

static void copyEntryFound(CONST_STRPTR name, BOOL isDirectory,
                           APTR userData) {
    struct CopyScan *scan = (struct CopyScan *)userData;
    UBYTE source[AGENT_PATH_LENGTH];
    UBYTE destination[AGENT_PATH_LENGTH];
    joinPath(source, sizeof(source), scan->source, name);
    joinPath(destination, sizeof(destination), scan->destination, name);
    if (isDirectory) {
        struct CopyScan inner;
        if (scan->depth >= AGENT_MAX_SEARCH_DEPTH)
            return;
        ensureDirectory(destination);
        inner.source = source;
        inner.destination = destination;
        inner.depth = scan->depth + 1;
        scanDirectory(source, copyEntryFound, &inner);
    } else {
        copyFile(source, destination);
    }
}

/* Make a name safe to use as a drawer name */
static void sanitizeName(STRPTR name) {
    STRPTR p;
    for (p = name; *p != '\0'; p++) {
        UBYTE c = (UBYTE)*p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
            *p = '-';
    }
}

BOOL agentImportSkill(CONST_STRPTR source, STRPTR nameOut, ULONG nameSize) {
    UBYTE skillFile[AGENT_PATH_LENGTH];
    UBYTE destination[AGENT_PATH_LENGTH];
    UBYTE name[108];
    STRPTR text = NULL;
    BOOL isUrl;
    BOOL fromDirectory = FALSE;

    if (nameOut != NULL && nameSize > 0)
        nameOut[0] = '\0';
    if (source == NULL || source[0] == '\0')
        return FALSE;
    isUrl = strncmp(source, "http://", 7) == 0 ||
            strncmp(source, "https://", 8) == 0;
    name[0] = '\0';

    if (isUrl) {
        struct ChatRequestSettings chatSettings;
        UBYTE host[256];
        UBYTE path[1024];
        UBYTE url[1280];
        UWORD port = 0;
        BOOL useSSL = TRUE;
        LONG status = 0;
        CONST_STRPTR blob;

        /* A GitHub page address is turned into the address of the file */
        strncpy(url, source, sizeof(url) - 1);
        url[sizeof(url) - 1] = '\0';
        blob = strstr(source, "/blob/");
        if (strncmp(source, "https://github.com/", 19) == 0 && blob != NULL) {
            ULONG repoLength = (ULONG)(blob - (source + 19));
            snprintf(url, sizeof(url), "https://raw.githubusercontent.com/%.*s/%s",
                     (int)repoLength, source + 19, blob + 6);
        }
        if (!parseHttpUrl(url, host, sizeof(host), &port, path, sizeof(path),
                          &useSSL))
            return FALSE;
        configGetActiveChatRequestSettings(&chatSettings);
        text = httpSendRequest(
            "GET", host, port, useSSL, path, "Accept: */*\r\n", NULL,
            chatSettings.useProxy, chatSettings.proxyHost,
            chatSettings.proxyPort, chatSettings.proxyUsesSSL,
            chatSettings.proxyRequiresAuth, chatSettings.proxyUsername,
            chatSettings.proxyPassword, &status, NULL, 0);
        if (text != NULL && status != 200) {
            FreeVec(text);
            text = NULL;
        }
    } else {
        joinPath(skillFile, sizeof(skillFile), source, "SKILL.md");
        if (pathExists(skillFile)) {
            fromDirectory = TRUE;
            strncpy(name, FilePart(source), sizeof(name) - 1);
            name[sizeof(name) - 1] = '\0';
        } else {
            strncpy(skillFile, source, sizeof(skillFile) - 1);
            skillFile[sizeof(skillFile) - 1] = '\0';
        }
        text = agentReadFile(skillFile, NULL);
    }
    if (text == NULL)
        return FALSE;

    /* The skill names itself in its front matter */
    {
        UBYTE value[108];
        if (frontMatterValue(text, "name", value, sizeof(value))) {
            strncpy(name, value, sizeof(name) - 1);
            name[sizeof(name) - 1] = '\0';
        }
    }
    /* A built-in skill keeps its name */
    if (name[0] == '\0' || findBuiltInSkill(name) != NULL) {
        FreeVec(text);
        return FALSE;
    }
    sanitizeName(name);

    joinPath(destination, sizeof(destination), AGENT_GLOBAL_SKILLS_DIR, name);
    ensureDirectory(destination);
    if (fromDirectory) {
        struct CopyScan scan;
        scan.source = source;
        scan.destination = destination;
        scan.depth = 0;
        scanDirectory(source, copyEntryFound, &scan);
    } else {
        joinPath(skillFile, sizeof(skillFile), destination, "SKILL.md");
        if (!agentWriteFile(skillFile, text, strlen(text))) {
            FreeVec(text);
            return FALSE;
        }
    }
    FreeVec(text);
    if (nameOut != NULL && nameSize > 0) {
        strncpy(nameOut, name, nameSize - 1);
        nameOut[nameSize - 1] = '\0';
    }
    loadSkillCatalog();
    return TRUE;
}

/* ------------------------------------------------------------------------
 * Skill list for the front end
 * ---------------------------------------------------------------------- */

void agentReloadSkills(void) { loadSkillCatalog(); }

static struct json_object *skillAt(ULONG index) {
    if (skills == NULL || index >= (ULONG)json_object_array_length(skills))
        return NULL;
    return json_object_array_get_idx(skills, index);
}

ULONG agentSkillCount(void) {
    return skills != NULL ? (ULONG)json_object_array_length(skills) : 0;
}

CONST_STRPTR agentSkillName(ULONG index) {
    return jsonString(skillAt(index), "name");
}

CONST_STRPTR agentSkillDescription(ULONG index) {
    return jsonString(skillAt(index), "description");
}

CONST_STRPTR agentSkillFile(ULONG index) {
    return jsonString(skillAt(index), "file");
}

AgentSkillScope agentSkillScope(ULONG index) {
    CONST_STRPTR scope =
        jsonString(skillAt(index), "scope");
    if (strcmp(scope, "builtin") == 0)
        return AGENT_SKILL_BUILT_IN;
    if (strcmp(scope, "project") == 0)
        return AGENT_SKILL_PROJECT;
    return AGENT_SKILL_GLOBAL;
}

/* Delete a drawer and everything in it. The names are collected first,
 * since a drawer must not change while it is being examined */
static void collectEntry(CONST_STRPTR name, BOOL isDirectory,
                         APTR userData) {
    struct json_object *entry = json_object_new_object();
    json_object_object_add(entry, "name", json_object_new_string(name));
    json_object_object_add(entry, "drawer",
                           json_object_new_boolean(isDirectory));
    json_object_array_add((struct json_object *)userData, entry);
}

static BOOL deleteTree(CONST_STRPTR path, ULONG depth) {
    struct json_object *entries = json_object_new_array();
    BOOL ok = TRUE;
    ULONG count;
    ULONG i;
    if (depth > AGENT_MAX_SEARCH_DEPTH) {
        json_object_put(entries);
        return FALSE;
    }
    scanDirectory(path, collectEntry, entries);
    count = (ULONG)json_object_array_length(entries);
    for (i = 0; i < count; i++) {
        struct json_object *entry = json_object_array_get_idx(entries, i);
        struct json_object *drawer = NULL;
        UBYTE child[AGENT_PATH_LENGTH];
        joinPath(child, sizeof(child), path, jsonString(entry, "name"));
        json_object_object_get_ex(entry, "drawer", &drawer);
        if (json_object_get_boolean(drawer)) {
            if (!deleteTree(child, depth + 1))
                ok = FALSE;
        } else {
            deleteDiskObject(child);
            if (pathExists(child))
                ok = FALSE;
        }
    }
    json_object_put(entries);
    deleteDiskObject(path);
    return ok && !pathExists(path);
}

BOOL agentDeleteSkill(ULONG index) {
    struct json_object *skill = skillAt(index);
    UBYTE directory[AGENT_PATH_LENGTH];
    UBYTE icon[AGENT_PATH_LENGTH + 8];
    BOOL ok;
    if (skill == NULL || agentRunning ||
        agentSkillScope(index) == AGENT_SKILL_BUILT_IN)
        return FALSE;
    strncpy(directory, jsonString(skill, "directory"), sizeof(directory) - 1);
    directory[sizeof(directory) - 1] = '\0';
    if (directory[0] == '\0' || !isSkillFile(jsonString(skill, "file")))
        return FALSE;
    ok = deleteTree(directory, 0);
    /* The drawer's icon, if it has one */
    snprintf(icon, sizeof(icon), "%s.info", directory);
    if (ok && pathExists(icon))
        deleteDiskObject(icon);
    loadSkillCatalog();
    return ok;
}

/* ------------------------------------------------------------------------
 * Slash commands
 * ---------------------------------------------------------------------- */

static void listCatalog(AgentOutputFunc output, struct json_object *array,
                        CONST_STRPTR prefix) {
    struct AgentBuffer buffer = {NULL, 0, 0};
    describeCatalog(&buffer, array, prefix);
    if (buffer.data != NULL)
        output(AGENT_OUTPUT_INFO, buffer.data);
    else
        output(AGENT_OUTPUT_INFO, "-\n");
    agentBufferFree(&buffer);
}

/* Replace $ARGUMENTS in a command file, or add the arguments at the end */
static STRPTR expandCommand(CONST_STRPTR body, CONST_STRPTR arguments) {
    struct AgentBuffer buffer = {NULL, 0, 0};
    CONST_STRPTR p = body;
    CONST_STRPTR match;
    BOOL replaced = FALSE;
    while ((match = strstr(p, "$ARGUMENTS")) != NULL) {
        agentBufferAppendLength(&buffer, p, (ULONG)(match - p));
        agentBufferAppend(&buffer, arguments);
        p = match + 10;
        replaced = TRUE;
    }
    agentBufferAppend(&buffer, p);
    if (!replaced && arguments[0] != '\0') {
        agentBufferAppend(&buffer, "\n\n");
        agentBufferAppend(&buffer, arguments);
    }
    return bufferTake(&buffer);
}

/**
 * Handle a slash command
 * @param promptOut receives an AllocVec'd prompt when the command turns into
 * a task for the model, or NULL when the command was answered here
 **/
static void handleSlashCommand(CONST_STRPTR line, AgentOutputFunc output,
                               STRPTR *promptOut) {
    static CONST_STRPTR approvalNames[] = {"ask", "readonly", "edits", "auto"};
    static CONST_STRPTR effortNames[] = {"default", "low", "medium", "high"};
    static CONST_STRPTR installerNames[] = {"user", "agent"};
    UBYTE name[64];
    CONST_STRPTR arguments = line + 1;
    struct json_object *entry;
    ULONG i = 0;

    *promptOut = NULL;
    while (*arguments != '\0' && *arguments != ' ' && *arguments != '\n' &&
           i + 1 < sizeof(name))
        name[i++] = *arguments++;
    name[i] = '\0';
    while (*arguments == ' ' || *arguments == '\n')
        arguments++;

    if (strcasecmp(name, "help") == 0) {
        outputLocal(output, STRING_AGENT_HELP);
        output(AGENT_OUTPUT_INFO, "\n");
    } else if (strcasecmp(name, "new") == 0 || strcasecmp(name, "clear") == 0) {
        agentNewSession();
        outputLocal(output, STRING_AGENT_SESSION_CLEARED);
        output(AGENT_OUTPUT_INFO, "\n");
    } else if (strcasecmp(name, "sessions") == 0) {
        ULONG count = agentSessionCount();
        LONG current = agentCurrentSession();
        UBYTE number[16];
        for (i = 0; i < count; i++) {
            CONST_STRPTR project = agentSessionProjectPath(i);
            snprintf(number, sizeof(number), "%lu. ", (unsigned long)(i + 1));
            output(AGENT_OUTPUT_INFO, (LONG)i == current ? "* " : "  ");
            output(AGENT_OUTPUT_INFO, number);
            output(AGENT_OUTPUT_INFO, agentSessionTitle(i));
            if (project[0] != '\0') {
                STRPTR projectUtf8 = agentToUtf8(project);
                output(AGENT_OUTPUT_INFO, " (");
                output(AGENT_OUTPUT_INFO, projectUtf8 != NULL ? projectUtf8 : "");
                output(AGENT_OUTPUT_INFO, ")");
                if (projectUtf8 != NULL)
                    FreeVec(projectUtf8);
            }
            output(AGENT_OUTPUT_INFO, "\n");
        }
        if (count == 0)
            output(AGENT_OUTPUT_INFO, "-\n");
    } else if (strcasecmp(name, "resume") == 0) {
        LONG number = atol(arguments);
        if (number >= 1 && (ULONG)number <= agentSessionCount() &&
            loadSession((ULONG)(number - 1))) {
            output(AGENT_OUTPUT_INFO, agentSessionTitle((ULONG)agentCurrentSession()));
            output(AGENT_OUTPUT_INFO, "\n");
        } else {
            outputLocal(output, STRING_AGENT_NO_SUCH_SESSION);
            output(AGENT_OUTPUT_INFO, "\n");
        }
    } else if (strcasecmp(name, "skills") == 0) {
        listCatalog(output, skills, "/");
    } else if (strcasecmp(name, "commands") == 0) {
        listCatalog(output, commands, "/");
    } else if (strcasecmp(name, "agents") == 0) {
        output(AGENT_OUTPUT_INFO, "- general\n");
        listCatalog(output, subagents, "");
    } else if (strcasecmp(name, "mcp") == 0) {
        struct AgentBuffer buffer = {NULL, 0, 0};
        struct json_object *tools = json_object_new_array();
        agentMcpAppendTools(tools);
        json_object_put(tools);
        agentMcpDescribe(&buffer);
        output(AGENT_OUTPUT_INFO, buffer.data != NULL ? buffer.data : "-\n");
        agentBufferFree(&buffer);
    } else if (strcasecmp(name, "projects") == 0) {
        ULONG count = agentProjectCount();
        LONG active = agentGetActiveProject();
        for (i = 0; i < count; i++) {
            STRPTR pathUtf8 = agentToUtf8(agentProjectPath(i));
            output(AGENT_OUTPUT_INFO, (LONG)i == active ? "* " : "- ");
            output(AGENT_OUTPUT_INFO, agentProjectName(i));
            output(AGENT_OUTPUT_INFO, " (");
            output(AGENT_OUTPUT_INFO, pathUtf8 != NULL ? pathUtf8 : "");
            output(AGENT_OUTPUT_INFO, ")\n");
            if (pathUtf8 != NULL)
                FreeVec(pathUtf8);
        }
        if (count == 0)
            output(AGENT_OUTPUT_INFO, "-\n");
    } else if (strcasecmp(name, "project") == 0) {
        ULONG count = agentProjectCount();
        LONG found = -1;
        for (i = 0; i < count; i++) {
            if (strcasecmp(agentProjectName(i), arguments) == 0)
                found = (LONG)i;
        }
        if (found >= 0 || arguments[0] == '\0' ||
            strcasecmp(arguments, "none") == 0) {
            agentSetActiveProject(found);
            output(AGENT_OUTPUT_INFO, found >= 0 ? agentProjectName((ULONG)found) : "-");
            output(AGENT_OUTPUT_INFO, "\n");
        } else {
            outputLocal(output, STRING_AGENT_NO_SUCH_PROJECT);
            output(AGENT_OUTPUT_INFO, "\n");
        }
    } else if (strcasecmp(name, "approval") == 0) {
        for (i = 0; i < AGENT_APPROVAL_COUNT; i++) {
            if (strcasecmp(arguments, approvalNames[i]) == 0)
                agentSetApprovalMode((AgentApprovalMode)i);
        }
        output(AGENT_OUTPUT_INFO, approvalNames[agentGetApprovalMode()]);
        output(AGENT_OUTPUT_INFO, "\n");
    } else if (strcasecmp(name, "effort") == 0) {
        for (i = 0; i < AGENT_EFFORT_COUNT; i++) {
            if (strcasecmp(arguments, effortNames[i]) == 0)
                agentSetEffort((AgentEffort)i);
        }
        output(AGENT_OUTPUT_INFO, effortNames[agentGetEffort()]);
        output(AGENT_OUTPUT_INFO, "\n");
    } else if (strcasecmp(name, "downloads") == 0 ||
               strcasecmp(name, "programs") == 0) {
        BOOL downloads = strcasecmp(name, "downloads") == 0;
        CONST_STRPTR drawer;
        STRPTR drawerUtf8;
        if (arguments[0] != '\0') {
            STRPTR local = agentToLocal(
                strcasecmp(arguments, "none") == 0 ? "" : arguments);
            if (downloads)
                agentSetDownloadDrawer(local != NULL ? local : "");
            else
                agentSetInstallDrawer(local != NULL ? local : "");
            if (local != NULL)
                FreeVec(local);
        }
        drawer = downloads ? agentGetDownloadDrawer() : agentGetInstallDrawer();
        drawerUtf8 = agentToUtf8(drawer);
        output(AGENT_OUTPUT_INFO, drawer[0] != '\0' && drawerUtf8 != NULL
                                      ? drawerUtf8
                                      : (STRPTR) "-");
        output(AGENT_OUTPUT_INFO, "\n");
        if (drawerUtf8 != NULL)
            FreeVec(drawerUtf8);
    } else if (strcasecmp(name, "installers") == 0) {
        for (i = 0; i < AGENT_INSTALLER_COUNT; i++) {
            if (strcasecmp(arguments, installerNames[i]) == 0)
                agentSetInstallerMode((AgentInstallerMode)i);
        }
        output(AGENT_OUTPUT_INFO, installerNames[agentGetInstallerMode()]);
        output(AGENT_OUTPUT_INFO, "\n");
    } else if (strcasecmp(name, "hosttools") == 0) {
        /* Only an emulated Amiga with Host-Tools has a host to prefer */
        if (!hostToolsAvailable()) {
            outputLocal(output, STRING_AGENT_HOST_TOOLS_MISSING);
            output(AGENT_OUTPUT_INFO, "\n");
        } else {
            if (strcasecmp(arguments, "on") == 0)
                agentSetPreferHostTools(TRUE);
            else if (strcasecmp(arguments, "off") == 0)
                agentSetPreferHostTools(FALSE);
            output(AGENT_OUTPUT_INFO,
                   agentGetPreferHostTools() ? "on" : "off");
            output(AGENT_OUTPUT_INFO, "\n");
        }
    } else if (strcasecmp(name, "model") == 0) {
        if (arguments[0] != '\0')
            agentSetModel(strcasecmp(arguments, "default") == 0 ? ""
                                                                 : arguments);
        output(AGENT_OUTPUT_INFO, agentEffectiveModel());
        output(AGENT_OUTPUT_INFO, "\n");
    } else if (strcasecmp(name, "import-skill") == 0) {
        UBYTE skillName[108];
        UBYTE message[256];
        STRPTR sourceLocal = agentToLocal(arguments);
        if (sourceLocal != NULL &&
            agentImportSkill(sourceLocal, skillName, sizeof(skillName)))
            snprintf(message, sizeof(message), STRING_AGENT_SKILL_IMPORTED,
                     skillName);
        else
            snprintf(message, sizeof(message), "%s",
                     STRING_AGENT_SKILL_IMPORT_FAILED);
        if (sourceLocal != NULL)
            FreeVec(sourceLocal);
        outputLocal(output, message);
        output(AGENT_OUTPUT_INFO, "\n");
    } else if (strcasecmp(name, "init") == 0) {
        UBYTE path[AGENT_PATH_LENGTH];
        struct AgentBuffer buffer = {NULL, 0, 0};
        STRPTR pathUtf8;
        agentInstructionsPath(path, sizeof(path));
        pathUtf8 = agentToUtf8(path);
        agentBufferAppend(
            &buffer,
            "Look through the active project: list its drawers and read the "
            "files that explain what it is and how it is built or used. Then "
            "write the file ");
        agentBufferAppend(&buffer, pathUtf8 != NULL ? pathUtf8 : "");
        agentBufferAppend(
            &buffer,
            " as short instructions for an agent working here: what the "
            "project is, how it is laid out, the commands to build, run or "
            "test it, and any rules the files show must be followed. Keep "
            "what is already in that file if it is still right. ");
        agentBufferAppend(&buffer, arguments);
        if (pathUtf8 != NULL)
            FreeVec(pathUtf8);
        *promptOut = bufferTake(&buffer);
    } else if (strcasecmp(name, "create-skill") == 0) {
        struct AgentBuffer buffer = {NULL, 0, 0};
        agentBufferAppend(
            &buffer,
            "Load the skill \"skill-creator\" with load_skill and follow it "
            "to create a new skill. The skill to create: ");
        agentBufferAppend(&buffer, arguments);
        *promptOut = bufferTake(&buffer);
    } else if ((entry = findByName(commands, name)) != NULL) {
        STRPTR text = readTextFileUtf8(jsonString(entry, "file"));
        if (text != NULL) {
            *promptOut = expandCommand(frontMatterBody(text), arguments);
            FreeVec(text);
        }
    } else if ((entry = findByName(skills, name)) != NULL) {
        struct AgentBuffer buffer = {NULL, 0, 0};
        agentBufferAppend(&buffer, "Load the skill \"");
        agentBufferAppend(&buffer, jsonString(entry, "name"));
        agentBufferAppend(&buffer, "\" with load_skill and follow it. ");
        agentBufferAppend(&buffer, arguments);
        *promptOut = bufferTake(&buffer);
    } else {
        UBYTE message[256];
        snprintf(message, sizeof(message), STRING_AGENT_UNKNOWN_COMMAND, name);
        outputLocal(output, message);
        output(AGENT_OUTPUT_INFO, "\n");
    }
}

BOOL agentRun(CONST_STRPTR prompt, AgentOutputFunc output) {
    struct ChatRequestSettings chatSettings;
    UBYTE projectMcpPath[AGENT_PATH_LENGTH];
    CONST_STRPTR project;
    STRPTR expanded = NULL;
    STRPTR system;
    STRPTR finalText;
    struct json_object *tools;
    struct json_object *item;
    CONST_STRPTR typed;
    BOOL ok = FALSE;

    if (prompt == NULL || settings == NULL)
        return FALSE;
    while (*prompt == ' ' || *prompt == '\n')
        prompt++;
    if (*prompt == '\0')
        return FALSE;
    /* The GUI keeps handling events while a tool runs, so an ARexx AGENT
     * command could arrive in the middle of a turn */
    if (agentRunning) {
        if (output != NULL)
            output(AGENT_OUTPUT_ERROR,
                   "The agent is already working on a task.");
        return FALSE;
    }
    agentRunning = TRUE;
    if (history == NULL)
        history = json_object_new_array();

    loadCatalog();
    project = activeProjectPath();
    configGetActiveChatRequestSettings(&chatSettings);
    projectMcpPath[0] = '\0';
    if (project[0] != '\0') {
        UBYTE directory[AGENT_PATH_LENGTH];
        joinPath(directory, sizeof(directory), project, ".agents");
        joinPath(projectMcpPath, sizeof(projectMcpPath), directory, "mcp.json");
    }
    agentMcpLoad(AGENT_GLOBAL_MCP_PATH,
                 projectMcpPath[0] != '\0' ? (CONST_STRPTR)projectMcpPath
                                           : NULL,
                 &chatSettings);

    /* The session is named after what the user typed, not what a command
     * expanded to */
    typed = prompt;
    if (prompt[0] == '/') {
        handleSlashCommand(prompt, output, &expanded);
        if (expanded == NULL) {
            updateStatusBar(STRING_READY, greenPen);
            agentRunning = FALSE;
            return TRUE;
        }
        prompt = expanded;
    }

    if (json_object_array_length(history) == 0)
        beginSession(typed);
    item = json_object_new_object();
    json_object_object_add(item, "type", json_object_new_string("user"));
    json_object_object_add(item, "text", json_object_new_string(prompt));
    /* A command is shown as typed, not as the prompt it expanded to */
    if (typed != prompt)
        json_object_object_add(item, "typed", json_object_new_string(typed));
    json_object_array_add(history, item);
    saveSession();

    setErrorRequestersSuppressed(TRUE);
    system = buildSystemPrompt(NULL);
    tools = buildTools(TRUE, NULL);
    finalText = runLoop(history, system, tools, agentEffectiveModel(), FALSE,
                        output, &ok);
    setErrorRequestersSuppressed(FALSE);
    showAfterDesktop();
    /* A message written as the agent was stopped has nowhere to go */
    {
        STRPTR leftover = takeUserMessage();
        if (leftover != NULL)
            FreeVec(leftover);
    }
    /* A picture of the screen is stale by the next turn and too big to keep */
    removeImages(history);
    json_object_put(tools);
    if (system != NULL)
        FreeVec(system);
    if (finalText != NULL)
        FreeVec(finalText);
    if (expanded != NULL)
        FreeVec(expanded);

    if (isRequestCancelled()) {
        STRPTR stopped = agentToUtf8(STRING_AGENT_STOPPED);
        if (output != NULL && stopped != NULL)
            output(AGENT_OUTPUT_ERROR, stopped);
        addNote(history, "error", stopped);
        if (stopped != NULL)
            FreeVec(stopped);
    }
    saveSession();
    updateStatusBar(ok ? STRING_READY : STRING_ERROR, ok ? greenPen : redPen);
    agentRunning = FALSE;
    return ok;
}

/* ------------------------------------------------------------------------
 * Start and end
 * ---------------------------------------------------------------------- */

LONG agentInit(void) {
    STRPTR text;

    ensureDirectory(AGENT_DIR);
    ensureDirectory(AGENT_GLOBAL_SKILLS_DIR);
    ensureDirectory(AGENT_GLOBAL_COMMANDS_DIR);
    ensureDirectory(AGENT_GLOBAL_AGENTS_DIR);

    text = agentReadFile(AGENT_SETTINGS_PATH, NULL);
    if (text != NULL) {
        settings = json_tokener_parse(text);
        FreeVec(text);
    }
    if (settings == NULL || !json_object_is_type(settings, json_type_object)) {
        if (settings != NULL)
            json_object_put(settings);
        settings = json_object_new_object();
        json_object_object_add(settings, "approvalMode",
                               json_object_new_int(AGENT_APPROVAL_ASK));
        json_object_object_add(settings, "effort",
                               json_object_new_int(AGENT_EFFORT_DEFAULT));
        json_object_object_add(settings, "model", json_object_new_string(""));
        json_object_object_add(settings, "downloadDrawer",
                               json_object_new_string(""));
        json_object_object_add(settings, "installDrawer",
                               json_object_new_string(""));
        json_object_object_add(settings, "installerMode",
                               json_object_new_int(AGENT_INSTALLER_USER));
        json_object_object_add(settings, "preferHostTools",
                               json_object_new_int(1));
        json_object_object_add(settings, "activeProject",
                               json_object_new_string(""));
        json_object_object_add(settings, "projects", json_object_new_array());
        json_object_object_add(settings, "allow", json_object_new_array());
    }

    /* Older versions stopped a task after a fixed number of steps */
    if (json_object_object_get_ex(settings, "maxSteps", NULL)) {
        json_object_object_del(settings, "maxSteps");
        saveSettings();
    }

    ensureDirectory(AGENT_SESSIONS_DIR);
    text = agentReadFile(AGENT_SESSION_INDEX_PATH, NULL);
    if (text != NULL) {
        sessionIndex = json_tokener_parse(text);
        FreeVec(text);
    }
    sessionIndexArray();

    /* Carry on with the session that was open last time */
    currentSessionId[0] = '\0';
    if (findSession(jsonString(settings, "currentSession")) >= 0) {
        strncpy(currentSessionId, jsonString(settings, "currentSession"),
                sizeof(currentSessionId) - 1);
        currentSessionId[sizeof(currentSessionId) - 1] = '\0';
        history = readSessionHistory(currentSessionId);
    } else {
        history = json_object_new_array();
    }

    /* Older versions kept a single session in session.json. It becomes the
     * first entry of the session list */
    text = agentReadFile(AGENT_OLD_SESSION_PATH, NULL);
    if (text != NULL) {
        struct json_object *old = json_tokener_parse(text);
        FreeVec(text);
        if (old != NULL && json_object_is_type(old, json_type_array) &&
            json_object_array_length(old) > 0 &&
            json_object_array_length(history) == 0) {
            ULONG count = (ULONG)json_object_array_length(old);
            CONST_STRPTR firstPrompt = "";
            ULONG i;
            for (i = 0; i < count && firstPrompt[0] == '\0'; i++) {
                struct json_object *item = json_object_array_get_idx(old, i);
                if (strcmp(jsonString(item, "type"), "user") == 0)
                    firstPrompt = jsonString(item, "text");
            }
            json_object_put(history);
            history = old;
            beginSession(firstPrompt);
            saveSession();
            deleteDiskObject(AGENT_OLD_SESSION_PATH);
        } else if (old != NULL) {
            /* An empty session has nothing worth keeping. A file that does
             * not parse is left alone */
            if (json_object_is_type(old, json_type_array) &&
                json_object_array_length(old) == 0)
                deleteDiskObject(AGENT_OLD_SESSION_PATH);
            json_object_put(old);
        }
    }
    return settings != NULL && history != NULL ? RETURN_OK : RETURN_ERROR;
}

void agentShutdown(void) {
    saveSession();
    agentMcpFree();
    if (history != NULL)
        json_object_put(history);
    if (sessionIndex != NULL)
        json_object_put(sessionIndex);
    sessionIndex = NULL;
    if (skills != NULL)
        json_object_put(skills);
    if (commands != NULL)
        json_object_put(commands);
    if (subagents != NULL)
        json_object_put(subagents);
    forgetSeenInstructions();
    if (settings != NULL)
        json_object_put(settings);
    history = NULL;
    skills = NULL;
    commands = NULL;
    subagents = NULL;
    settings = NULL;
}
