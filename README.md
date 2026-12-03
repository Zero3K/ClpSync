# ClpSync

ClpSync synchronizes clipboard contents between Windows machines through one
shared `.clp` file. A Windows service starts a clipboard worker in each active
interactive session; the service itself cannot access those clipboards.

## Build

Open `ClpSync.sln` in Visual Studio 2019 and build **Release | Win32**.
In Visual Studio Installer, select **Desktop development with C++** and these
individual components:

- **C++ Windows XP support for VS 2017 (v141) tools** (includes Windows 7.1A SDK)
- **MSVC v141 - VS 2017 C++ x64/x86 build tools**
- **Windows 10 SDK (10.0.19041.0)**, including its Universal CRT headers and libraries

The project uses the 7.1A SDK for Windows APIs and the Windows 10 SDK for
the Universal CRT. If `ctype.h` is missing, verify that the Windows 10 SDK
component is installed, then restart Visual Studio and rebuild. The project
uses `v141_xp`, the static runtime, and the Windows Server 2003 API target;
the ordinary VS 2019 v142 runtime does not support Server 2003. The 32-bit
executable also runs on 64-bit Windows.

## Install and use

1. Copy the executable to a permanent local directory for the signed-in user.
2. Create a shared folder and grant each participating user account read,
   write, create, delete, and rename access. Use the same UNC path on every
   machine. Use the UNC path; mapped drive letters may not be available at
   sign-in.
3. From a command prompt on each machine, run:

   ```cmd
   ClpSync.exe --install "\\server\share\clipboard.clp"
   ```

   Installation registers ClpSync to start automatically for the current
   Windows user and starts a hidden clipboard worker immediately. The worker
   runs with that user's credentials and accesses the share as that user.
4. To remove automatic startup and stop the current session's worker, run
   `ClpSync.exe --uninstall`. To run a worker manually in the current session, use
   `ClpSync.exe --run "\\server\share\clipboard.clp"`; it runs until the
   process is closed.

The existing shared file is applied when a worker starts; if it does not exist,
the first available supported clipboard is saved. Subsequent local clipboard
changes are published and other workers poll for them. Concurrent changes use
last-writer-wins semantics. If the share is temporarily unavailable, workers
retry. The automatic-start worker runs when the registered user signs in.

The NT-format `.clp` file contains Unicode and ANSI text, DIB images, locale,
and the registered HTML and Rich Text formats when available, up to 16 MiB.
Other formats, including file transfers and GDI/metafile handles, are not
synchronized. An unsupported-only or empty clipboard does not erase the shared
file. The file is not encrypted: it can contain sensitive clipboard data, and
anyone with write access can change every participating clipboard. Restrict
share and filesystem permissions to trusted users and secure the network.
