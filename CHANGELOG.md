# Changelog

## 4.0.0

- Agent tab: the model works on a task with tools until it is done. Tools for AmigaDOS Shell commands, reading, writing, editing, listing and searching files, file type identification, reading web pages, downloading files, generating pictures, ARexx ports and commands, skills, subagents and remote MCP servers
- Agent approval modes (Ask before changes, Read only, Accept file edits, Full auto) with Allow once / Always allow / Deny requesters and per-project remembered approvals
- Agent projects, AGENTS.md instruction files, skills in the Agent Skills layout (use, import and creation), your own slash commands, subagents, model override and reasoning effort
- Agent works with OpenAI, Google Gemini, SpaceXAI Grok, Anthropic Claude and custom OpenAI-compatible servers
- Agent desktop control: screenshot, mouse and keyboard tools for programs that cannot be driven from the shell or ARexx. AmigaGPT closes its windows while the agent works on the desktop and shows a small agent control window instead, with the agent's current step, a field to send it a message and a Stop button. The agent waits while you type, keeps clear of the control window and reads your message after its current step
- Agent host_command tool: under Amiberry with the Host-Tools commands installed, the agent can run commands on the host computer for work that is impossible or impractical on the Amiga
- Agent transcript shows the model's reasoning, tool calls, replies and errors each in their own style, with user messages and replies in bubbles as on the Chat tab. Reasoning, tool calls and errors are saved with the session and shown again when it is reopened
- ARexx AGENT command runs an agent turn from a script, in the app and the daemon
- Blank speech profile API keys auto import from matching chat provider profiles
- New text editor and conversation view written from scratch for AmigaGPT. Replies are shown with Markdown formatting: headings, bold, italic, strike-through, inline code, code blocks, quotes, bullet, numbered and task lists, rules, tables, links and pictures
- Chat and Agent conversations are shown as message bubbles: your messages on one side and the AI's on the other
- Replies appear as they stream in, already formatted, without redrawing the whole conversation for every new piece of text, and conversations of any length can be shown
- Prompt fields show Markdown as you type, with its markup dimmed. Return sends, Shift+Return starts a new line
- Click a link in a conversation to open it in your web browser through the system's URL handler (openurl.library on AmigaOS 3 and MorphOS, the URL: device on AmigaOS 4, or the OpenURL command there when that is installed instead), or a picture to open it in MultiView. If no browser can be opened, a requester says so instead of the click doing nothing. Pictures attached to a message are shown in the conversation
- Edit menu Copy and Select All also work in the Chat and Agent conversation views
- MCC_TextEditor, ActionTextEditor.mcc and MCC_NFloattext are no longer needed
- The fonts, colours and chat bubbles (side, width and colours) are set on the BestTextEditor page of MUI Settings, including separate backgrounds and text colours for the prompt fields and the conversations, which replaces the Fixed width fonts, User text alignment and Assistant text alignment items of the View menu
- Full UTF-8 text with colour emoji: conversations keep every character of a reply instead of turning those outside the system character set into "?". Emoji are drawn in colour at the height of the text, including skin tones, flags and ZWJ sequences (Twemoji graphics, installed as BestTextEditor.emoji next to BestTextEditor.mcc), common punctuation the system character set lacks is drawn with a look-alike, and anything else shows as a box
- Japanese, Chinese, Korean, Cyrillic, Greek and other characters the system character set lacks can be drawn instead of shown as boxes. Convert TrueType font... on the BestTextEditor page of MUI Settings turns a TrueType or OpenType font into an Amiga bitmap font in the sizes you choose: a normal FONTS: font with the system character set, usable as the text or code font in any program, plus every other character of the font. Pick it as the Unicode font (or as the text font) and BestTextEditor draws those characters from it; characters it lacks are taken from your other converted fonts, those made in the size of your text first. Converted fonts need no font engine or FPU and draw at the speed of any Amiga font. On AmigaOS 4 an outline font installed with FTManager can also be the Unicode font. Japanese, Chinese and Korean text wraps between characters as well as at spaces
- Emoji and other characters pasted into the Chat and Agent prompts are sent as they are. Copying from a text field puts the text on the clipboard both in the system character set and as UTF-8, and pasting prefers the UTF-8 version
- Chat and Agent no longer tell the model to avoid emoji and characters outside the Amiga character set in its replies, since the conversation now shows them. The agent is still told to write files in ISO 8859-1 so other Amiga programs can read them, and AmigaGPTD keeps the old instruction because its replies go to ARexx in the system character set
- BestTextEditor.mcc keeps its text as UTF-8 and talks the system character set to programs by default, like TextEditor.mcc, or UTF-8 with the new MUIA_BestTextEditor_UTF8 attribute
- Running ARexx scripts from within AmigaGPT now properly inherits your shell PATH
- The Print and "Open Documentation" menu items are now asynchronous so no longer halt AmigaGPT when you use them
- The Help key opens the documentation at the topic for the part of the window under the mouse pointer
- One Settings window (Project > Settings..., Right-Amiga + S) with Chat, Image, Speech, Connection and Agent tabs replaces the separate chat, image, speech and proxy settings windows. The Chat, Image and Connection menus are gone. OK saves every tab, and a field that is not valid shows its tab and keeps the window open
- Agent tab of the Settings window: agent model and effort, the download and programs drawers, who goes through a package's installer, and Instructions, MCP servers and Skills buttons
- Agent sessions are saved in a list: start a new one, go back to an earlier one or delete it. Each session belongs to the project it ran in. /sessions lists them from the prompt
- New project and Delete project buttons on the Agent tab
- Skill manager window lists the built-in skills, those for every project and those for the current project, and imports, edits and deletes them
- The agent saves downloads in a download drawer you choose and installs programs in a programs drawer, set in Settings or with /downloads and /programs. A package with an installer is always installed through it: the new run_installer tool opens it, and either you go through it or the agent does with the screenshot, mouse and keyboard tools (/installers)
- The agent always asks before a shell command removes an assign, even in Full auto or when Assign was allowed before, because removing one can cut off libraries or AmigaGPT's own files
- Prefer host tools agent setting and /hosttools command: on an emulated Amiga with Host-Tools, the agent does compiling, converting and downloading on the host. It builds C and C++ with Docker and the amiga-compiler images there, and on AmigaOS 3 it compiles natively with the GCC: toolchain, offering to install it from Aminet when it is missing. The setting is greyed out without Host-Tools, and /hosttools says how to get it
- When a model refuses the effort setting, the agent asks again without it and remembers that for the model. An empty answer from the model is asked again instead of ending the task, and Gemini 1.x and 2.x get a thinking budget instead of an effort level
- OpenAI speech now uses the Realtime API with gpt-realtime-2.1-mini, adding the cedar and marin voices. Older selections of fable, nova and onyx play with marin. Custom profiles can still use Speech API models
- New default models: gpt-6.2-sol, gemini-4-hydrogen, grok-4.7 and claude-sonnet-5-5 for chat, gpt-image-2.6-flare and gemini-nano-banana-2.1 for images, and Eleven v4 and Eleven v4 Turbo for ElevenLabs speech. Default voices are marin (OpenAI), Talia (ElevenLabs) and ara (SpaceXAI)
- AudioPlayer.mcc 1.1 bundled for all three platforms
- AHI unit setting on the Speech tab of the Settings window chooses which ahi.device unit (0 to 3) speech plays through, so it can use a unit whose AHI mode shares the sound hardware with other programs. If the unit cannot be opened, the error now says so and points to this setting
- Fix a crash or corrupted memory when a chat or agent reply, or a single streamed piece of one, was larger than 64 KB. Replies up to 8 MB are now read, and anything larger stops with an error
- Fix AmigaGPT and AmigaGPTD keeping AHI unit 0 allocated the whole time a cloud voice (OpenAI, ElevenLabs, SpaceXAI, OpenVox) was selected, which silenced every other program using AHI on drivers that allow only one allocation, such as paula.audio and uae.audio. AHI is now opened only while speech is playing and released as soon as it ends, is stopped or is paused
- Fix MorphOS stopping with an AN_BadFreeAddr alert, and possible memory corruption on AmigaOS 3 and 4. Sending a chat message that is then spoken needed more than the 32 KB stack AmigaGPT runs with, and the overflow damaged memory that was freed later. The large buffers of the chat, speech, picture, model list and download requests and of the shell tool are now allocated instead of placed on the stack, which brings that path from about 37 KB to under 8 KB, and on MorphOS AmigaGPT also runs with a 256 KB stack
- Fix a crash when the shell command the AI wants to run contains a "%", which the confirmation requester read as a format code
- Fix the Proxy-Authorization header being sent empty (and the credentials leaked) when a proxy needs a user name and password, in the model list, SSL proxy and file download requests
- Fix a possible crash when generating an image with an empty or blank prompt, or when the returned picture data could not be decoded


## 3.4.0 (2026-10-08)

- Speech tab for generating reusable spoken phrases as WAV files, with phrase history, an interactive waveform with play/pause, stop and rewind symbols, speech profile details, Regenerate, Save Speech Copy, file attachments and Generate text with AI
- ARexx SPEAKTEXT now saves WAV (default) or raw PCM for every speech backend, including narrator.device and flite.device, when OUTPUT is given
- LISTAUDIOFORMATS now reports wav and pcm
- Main window tabs renamed to Chat, Image and Speech
- Send, Create and Generate change to Stop while a request is in progress, and abort that request. After a Chat reply is being read aloud, Send stays on Stop and interrupts playback
- Expert mode in the installer  now asks whether to install AmigaGPTD, including on AmiKit, instead of always copying the daemon
- On AmiKit the installer writes the AMIGAGPT: assign and optional daemon start to KIT-Startup instead of S:User-Startup
- Extracted the Return-to-submit editor and speech waveform into public MUI classes ActionTextEditor.mcc and AudioPlayer.mcc. The installer copies them into MUI:Libs/MUI (or SYS:Classes/MUI on MorphOS)
- Fix MorphOS asking to insert volume "." at launch when Ambient left the current directory unset and MUI searched there for an icon or .mcc
- Fix MorphOS chat hanging on "Connecting..." after a successful profile test
- Fix file uploads through Cloudflare (AmiKit) failing with a connect error because Report-To header JSON was parsed instead of the Files API body

## 3.3.0 (2026-08-29)

- Rename the xAI provider to SpaceXAI throughout the chat, image and speech provider settings; existing configs and ARexx scripts using the old name keep working
- New default chat models: gpt-5.6-terra (OpenAI), gemini-flash-latest (Google Gemini), claude-sonnet-5 (Anthropic Claude) and grok-4.5 (SpaceXAI Grok)
- New default image models: gpt-image-2 (OpenAI), gemini-3-pro-image (Google Gemini) and grok-imagine-image-2.0 (SpaceXAI Grok)
- Fetched models now filter out non-relevant models
- Code Interpreter is now enabled by default for all built-in chat providers
- Model and voice lists are now sorted alphabetically, both for the prepopulated lists shown on first launch and for lists refreshed with the Fetch button
- Fix the busy bar at the bottom of the main window animating forever after generating an image, and keep it running for the whole request instead of blanking out as soon as the request was sent
- Attach reference images to an image generation prompt so the model can edit, restyle or combine pictures you already have
- Edit button on a generated image starts a fresh prompt with that picture already attached as a reference
- ARexx CREATEIMAGE supports A=ATTACH to send one or more reference images with the prompt
- Fix every second chat message failing with providers that do not retain responses (SpaceXAI Grok), which made ARexx SENDMESSAGE and the AskGPT script only work every second time
- Fix ARexx SENDMESSAGE returning an empty RESULT instead of the error text when the provider reports errors as a plain string rather than an object
- Improved memory management for AmigaGPTTextEditor
- AmigaGPTTextEditor no longer crashes in MUI 3.8 on app exit
- AmigaGPTTextEditor now enabled for MUI 3.8. (Can now push enter to send message / shift + enter to create new line)

## 3.2.1 (2026-08-26)

- Fix follow-up chat failing with "No tool output found for function call" after the model used the shell tool (ARexx/KIT and the GUI)
- Treat AmiKit (KIT) OpenAI proxy hosts (any URL containing "amikit") as OpenAI so file attachments, downloads and the hosted code interpreter work through the proxy
- Fix an issue causing the app to not launch from Workbench

## 3.2.0 (2026-08-24)

- Attach files to the prompt with automatic file type detection
- Download files created in the response
- Chat profile option to enable the provider's hosted code interpreter
- ARexx SENDMESSAGE supports CI=CODEINTERPRETER to force the hosted code interpreter on
- ARexx SENDMESSAGE supports A=ATTACH to send one or more files with the prompt
- ARexx SENDMESSAGE supports D=DESTINATION to download files the model returns (defaults to the current directory)
- Upgrade AmiSSL version to 5.27
- Recompiled with latest libnix
- Recompiled with optimsised build of json-c
- Recompiled with latest MorphOS SDK 3.20
- No longer uses base relative code to prevent crahes from accidental trashing of the base register (A4)
- Added an entry to the special thanks section
- Installer has updated text and no longer asks where to install the locale files (forces an installation to LOCALE:)
- Window titles no longer include a trailing ellipsis; that remains on the matching menu items only
- Rename textedit_translate_norwegian.rexx to textedit_translate_no.rexx so the name fits FFS
- Add show_received_file.rexx, which downloads a file from the model and opens it in MultiView (via SYS:Utilities/MultiView)
- Installer sets the script protect bit on the bundled ARexx scripts so they can be run from the Shell without RX

## 3.1.0 (2026-08-16)

- Support speech from an OpenVox server
- Prevent unnecessary console windows opening up
- Wrap all requester message text to automatically fit
- Status bar no longer displays an unwanted trailing character
- Edit menu items are disabled unless the chat or image input text field has the keyboard focus
- Improve speech error handling to fix crashes
- No longer try to use AHI if the speech system doesn't use it
- Reset loading bar when loading is complete

## 3.0.0 (2026-07-01)

- Profile settings: New panels to manage chat, image and speech providers
- Chat and Image menus replace the single OpenAI menu; model selection is now in "Chat Provider Settings" and "Image Provider Settings"
- Fetch latest models available from the server
- System prompt setting is now a chat profile setting rather than a global one
- New Speech Provider Settings window for setting your speech provider and options, creating speech profiles and testing your current speech settings
- New config options for the Workbench speech systems: rate, pitch, mode (natural/robotic) and sex
- ARexx SENDMESSAGE, CREATEIMAGE and SPEAKTEXT support PR=PROFILE to choose profile; new LISTPROFILES command
- ARexx SENDMESSAGE supports SF=SYSTEMFILE to use the contents of a file as the system prompt
- New powerful Shell Tool option to ask ChatGPT to run any command on your system in the shell
- The daemon (AmigaGPTD) now maintains conversation history in T: for context across ARexx calls until reboot
- The installer is now compatible with AmiKit
- Speech now runs in the background so the app can remain responsive while it's speaking
- Added a button to stop speaking
- ARexx SPEAKTEXT and LISTVOICES support voices for all speech profiles
- New NEWCHAT ARexx command to clear daemon conversation history
- Support for Anthropic Claude for chat
- Support for Anthropic Claude for image generation
- Support for xAI Grok for chat
- Support for xAI Grok for image generation
- Support for xAI Grok for Text-To-Speech
- Added streaming support in chat for Google Gemini
- Support for Google Gemini for image generation
- Automatically instructs the chat server to not use unicode characters the Amiga cannot display such as emoji since these characters display in AmigaGPT as question marks
- All config options are now immediately saved to disk
- Added NEWCHAT and PROFILE=PR options for AskGPT
- ARexx say.rexx now supports different profiles and voices
- The returned chat response string in ARexx will no longer contain unnecessary characters such as escape backslashes and escaped markdown characters
- Removed the maximum size limit for conversations. Chat max length is now only determined by available memory and the model's context window
- Greatly improved performance and memory usage when sending chat messages in the Responses API
- Fix bug where conversation titles were getting displayed in the incorrect encoding
- Fix bug where the app would get stuck after sending a few messages to Gemini
- Fix bug where say.rexx did not ask you what you want to say
- Fix bug where the first paragraph in every response is always black even if you have custom colours set
- Fix bug where a missing or incorrect API key could cause the app to enter an infinite loop of displaying an error and retrying
- Correctly handle reponses that contain JSON in the response header such as those received from Cloudflare

## 2.17.0 (2025-12-22)

- Add support for Elevenlabs TTS
- Cut, Copy, Paste, Select All and Clear commands now work for the text input box in image generation mode
- Chat system now works for custom LLM servers using the completions endpoint

## 2.16.0 (2025-12-18)

- Add GPT Image 1.5 and GPT Image 1 Mini image models
- Add ability to select image output format (JPG/PNG)
- Deleting images actually now properly deletes them from disk

## 2.15.0 (2025-12-13)

- Add support for setting custom provider endpoint and endpoint URL
- Add chat/completions endpoint support for custom providers for compatibility with providers such as Google Gemini

## 2.14.0 (2025-12-13)

- Add GPT 5.2 and GPT 5.2 Pro chat models

## 2.13.2 (2025-12-06)

- Chat now scrolls to the bottom instead of the top when you send a chat message

## 2.13.1 (2025-11-30)

- Fix AskGPT crashing when running it without a GUI
- Fix crash in ARexx SENDMESSAGE handler if there's an error response from the server

## 2.13.0 (2025-11-29)

- Add support for custom chat servers that conform to the OpenAI API so you can chat with alternative LLM servers hosted in your local network or on the internet
- Add ability for ChatGPT to search the web (enabled by default)
- Add "AskGPT" commandline utility. You can ask AmigaGPT anything from the shell with the "AskGPT" command
- Add support for the GPT-5.1 chat model
- Fix crash in joke.rexx when asking for another joke
- Fix bug where the new conversation is not the selected conversation in the conversation list
- Fix bug where starting a new conversation after deleting a conversation would briefly show the old conversation in the chat window before it gets a response from the server
- Fix freeze when starting a new conversation after the previous conversation ended in an error

## 2.12.0 (2025-09-22)

- Add "verse" OpenAI voice
- Add ability for ARexx command "SPEAKTEXT" to save audio to file of various audio formats
- The say.rexx script now asks if you want to play the audio or save to a file with audio format selection
- Improve display of Text To Speech errors
- Most ARexx parameters now use sensible defaults instead of reading from AmigaGPT config
- Fix bug where conversation titles and ARexx SENDMESSAGE responses were enclosed in quotes

## 2.11.2 (2025-09-14)

- Improve handling of server disconnections
- Fix occasional crash downloading chat responses
- Startup script for the daemon in AmigaOS 4 and MorphOS no longer cause errors
- The say.rexx script now works with the daemon

## 2.11.1 (2025-09-10)

- Can now quit the app and daemon with CTRL-C in the shell
- AmigaGPTD now shows errors in requesters
- AmigaGPTD now launches with sufficient stack size
- Launching ARexx scripts from AmigaGPT now finds RX on earlier versions of AmigaOS 3
- Say.rexx script now lets you select a voice

## 2.11.0 (2025-09-09)

- New daemon app (AmigaGPTD). An app that has no GUI and can run in the background. If you have this running, there is no longer any need to have the main AmigaGPT app open if you want to use AmigaGPT's commands in ARexx. The daemon listens on the ARexx port named "AMIGAGPTD" so make sure your scripts try to connect to this new port first, and if it fails, attempt connecting to "AMIGAGPT" which is still the port used by the main app
- Chat message responses from ARexx now put escape sequences in the returned string instead of using control characters (e.g. \n instead of 0x0A) to make them easier to work with in ARexx scripts
- Automatically retry sending or receiving data if the request was made before the handshake had completed
- Greatly improved error reporting for connection errors. It now can show the user a much more detailed and useful error message if something goes wrong
- Added a 3 minute timeout for waiting for a response from the API so it will give up after 3 minutes with an error message instead of waiting forever and making AmigaGPT permanently stuck
- Stop the ARexx scripts that delete a temporary file from announcing the deletion to the user in the console
- Change the default program for the readme and the guide to both be MultiView
- Installer now installs the updated and new ARexx scripts if an older version of AmigaGPT is already installed

## 2.10.0 (2025-08-17)

- Added menu option to print the conversation with the printer
- Now uses native MUI screen management (set screen in System menu in MUI settings)
- Added menu option to clear the MUI settings
- Added more entries to PATH in the ARexx execution environment so ARexx can run more commands just from their name
- Improve error handling in chat responses
- Restore backwards compatibility with AmigaOS 3.1
- Enter key to submit text now works in MUI 3.9 (not earlier)
- Fix crash opening the "About AmigaGPT" window on MUI 3.9

## 2.9.0 (2025-08-09)

- Added gpt-5 chat models and make this the default chat model
- Fixed bad characters in About AmigaGPT window
- Fix crash switching to fixed width fonts

## 2.8.1 (2025-08-04)

- Fixed some menu items not working
- The window position and size is now remembered between sessions
- Fixed license label in the About AmigaGPT window

## 2.8.0 (2025-08-02)

- Add "Fixed width fonts" item in the "View" menu to toggle fixed width fonts for the chat input and chat output
- Add "User text alignment" and "Assistant text alignment" items in the "View" menu to set the alignment of user and assistant messages in the chat

## 2.7.0 (2025-07-27)

- Stop the stack size warning appearing on MorphOS
- Running ARexx scripts now working in MorphOS (requires the 68k version of rexxsyslib.library installed)
- Fix bug where the conversation window will say "(null)" if the user clicks in the conversation list below all the entries
- Chat window scrolls to bottom when new text is received
- Can now send the message by pressing return (right shift + return will create a new line without sending) (MUI 5 only)
- The status bar now has a dark background to make the status more visible
- Fixed bug where your sent message does not get formatted correctly if it has more than 1 line
- While receiving a message, the chat window only shows the current message. This dramatically speeds up text rendering. Long conversations no longer become increasingly sluggish after every new message

## 2.6.0 (2025-05-06)

- Added GPT Image 1 image model
- Added GPT-4.1 mini and GPT-4.1 nano chat models
- Retrieves image data directly from OpenAI instead of downloading from file server to speed up image retrieval
- Error messages can now be displayed in a requester if MUI is not finished initialising the app
- Now displays an informative error message if you are attempting to generate an image when you have insufficient credits in your OpenAI API account
- M68k version compiled with extra optimisations for faster code
- Fixed bug where AmigaGPT would get stuck after sending multiple chat messages
- Fixed the bsdsocket.library error that appears on MorphOS if the app is closed before it has finished loading
- Fix crash when toggling speech enabled in menu
- Fix crash when generating an image when OpenAI reports an error

## 2.5.0 (2025-04-25)

- Added an ARexx menu to allow you to run your own scripts. ARexx is not yet implemented in MorphOS so you can try installing the 68k version of ARexx and see if that works.
- Added sample scripts
- Status bar background colour adjusted to improve readability
- Latest OpenAI chat models added (gpt-4.1, o3, o4-mini)
- The menu has been rewritten and now gets built dynamically. It will now automatically create menu options for all the available models. This will make adding new models much easier and quicker

## 2.4.0 (2025-04-05)

- ARexx port added to allow issuing AmigaGPT commands from another app or from a script
- Fixed bug where the About AmigaGPT window wouldn't display all the text correctly
- Latest OpenAI chat models added
- Latest OpenAI text to speech models added
- Latest OpenAI text to speech voices added
- Can now give instructions to the OpenAI voice to change how it sounds (only works for the gpt-4o-mini-tts model)
- Chat now uses the new Responses endpoint instead of the Chat Completions one to allow for future expansion

## 2.3.1 (2025-03-30)

- Fix broken error requester in MorphOS
- Fix incorrect language name for english-british for OS4
- Running the "Version" command on the AmigaGPT executable will now report the version and build date
- The installer in MorphOS will now properly ask where you want to install the readme

## 2.3.0 (2025-03-23)

- New installer for easy and customisable installation
- Localisation support for 22 languages
- Removed close gadgets from API Key and Chat System requester windows
- Chat system requester text entry field is now multiline and supports clipboard

## 2.2.0 (2025-01-04)

- Support for ApolloOS
- Image preview now works in MorphOS and in MUI 3 (AmigaGPT now has MCC_Guigfx as a prerequisite)
- Replace the chat output sections from MCC_TextEditor class to MCC_NFloattext for improved memory usage and compatibility with ApolloOS
- Improved encoding to and from UTF-8 with enhanced character lookalike remapping (AmigaGPT now has codesets.library as a prerequisite)
- Fix crash when the first data chunk received from OpenAI is smaller than the HTTP header
- Fix crash when OpenAI sends a blank content string

## 2.1.2 (2024-12-31)

- Fix bug where not all messages were being saved in a new conversation
- Fix menu items not being selectable

## 2.1.1 (2024-12-30)

- Add more clear error message when the user's installed AmiSSL version is too old

## 2.1.0 (2024-12-28)

- Add proxy server support

## 2.0.2 (2024-12-24)

- Fix memory leaks
- Make more resiliant to connection errors or disconnections

## 2.0.1 (2024-12-23)

- Fix a bug preventing you being able to create a new image after making one
- Fix crash when receiving an error generating an image

## 2.0.0 (2024-12-22)

- Completely replace ReAction with MUI 5 with backwards compatibility with MUI 3
- Now fully compatible with AmigaOS 3.1
- New native version for MorphOS
- Enhanced "About AmigaGPT" panel
- New "About MUI" panel
- Fix memory leak when receiving messages
- View instant preview of generated images (MUI 5 only and not supported in MorphOS)
- Updated to the latest OpenAI models

## 1.6.3 (2024-09-18)

- Fixed error receiving chat messages

## 1.6.2 (2024-09-01)

- Increase max OpenAI API key size to 256 characters

## 1.6.1 (2024-08-31)

- Default to speech disabled
- Fix crash when trying to close speech system when it failed to initialise

## 1.6.0 (2024-08-10)

- Add the GPT4o Mini model
- Remove the unused Accent menu item from OS4 version
- Fix bug where some voice menu items in the OS4 version fail to display a checkmark after you select it

## 1.5.1 (2024-06-26)

- Send button no longer appears after image creation
- Create image button stays disabled after image creation. Select new image to create a new one
- Updated to latest json-c

## 1.5.0 (2024-05-18)

- Support for OpenAI text to speech voices. Fast internet connection recommended
- Updated to latest OpenAI chat models (including GPT-4o which will only work for ChatGPT Plus subscribers for now)
- Removed debug symbols for faster and smaller executable

## 1.4.6 (2024-04-13)

- Send button no longer appears in top left corner after closing a generated image for Amiga 3.X

## 1.4.5 (2024-04-06)

- Fixes the stack size calculation so it will no longer warn you that the stack size is too small if it really isn't

## 1.4.4 (2024-03-23)

- Fixes a bug in chat mode in AmigaOS 3.X where the send button stays disabled after an error occurs
- Change the stack size in the program .info file to the recommended 32768 bytes
- Fix bug where accents were not loaded properly resulting in the speech to fail

## 1.4.3 (2024-02-08)

- Updated to the latest OpenAI chat models
- Fix crash when config.json doesn't exist
- Fix crash when selecting the root menu items
- Adjust screen colours to enhance visibility
- Improved error handling for connection errors
- Use a stack cookie to set minimum stack size to 32768 bytes (AmigaOS 3.1.4 or higher required)
- Shows a warning if the stack size is smaller than 32768 bytes (AmigaOS 3 only)
- Send button no longer appears in corner of screen on image mode in 3.X after an error message is dismissed

## 1.4.2 (2024-01-31)

- Replaced clicktabs for AmigaOS 3.X since the version is too old and will crash. 3.X users can select the mode at startup.

## 1.4.1 (2024-01-22)

- Fixed bug where the prompt textbox remains in a readonly state when switching from image mode to chat mode

## 1.4.0 (2024-01-21)

- AI image generation! Switch between chat and image generation mode by clicking the tabs at the top of the screen
- Colour tweaks
- Status bar shows more information and colours
- About screen can now be dismissed with any key press or mouse click
- The OpenAI API key requester now populates with the existing key if it exists so you can more easily find and fix typos in the key
- Added the ability to set the chat system (new "Chat System" menu item)
- Fix crash when having a conversation consisting of a few messages

## 1.3.1 (2023-12-02)

- Fix pasting into chat input textbox (AmigaOS 3.2 and 4.1 only for now)
- Remove trailing newline from user messages
- Enclose all user lines in asterisks to make bold
- Fix memory leak that was present in downloading responses from OpenAI

## 1.3.0 (2023-11-14)

- Native PPC version for AmigaOS 4.1
- Scrollbar works again
- Improve response handling from OpenAI preventing a crash
- Latest OpenAI models added

## 1.2.1 (2023-11-04)

- Now fully backwards compatible with Cloanto's AmigaOS 3.X (included in Amiga Forever)

## 1.2.0 (2023-10-04)

- Now fully backwards compatible with AmigaOS 3.9

## 1.1.0 (2023-07-22)

- Now supports characters from Western languages other than English
- Blank responses from OpenAI no longer cause a crash

## 1.0.1 (2023-06-24)

- After setting UI font, the font is now applied fully without needing to restart the app

## 1.0 (2023-06-17)

- Initial release
