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

1. Copy the executable to a permanent local directory on each machine.
2. Make the same `.clp` file accessible from every machine and grant each
   participating user account read, write, create, delete, and rename access.
   For a network share, use its UNC path directly; mapped drive letters are not
   available to the service. For a host and guest, you can instead configure a
   shared folder in your virtualization software and use the folder's local
   path on each machine. The paths can differ as long as they refer to the same
   shared file.
3. From an elevated command prompt on each machine, run:

   ```cmd
   ClpSync.exe --install "\\server\share\clipboard.clp"
   ```

   With a hypervisor shared folder, pass the path exposed on that machine
   instead, for example `ClpSync.exe --install "C:\VMShare\clipboard.clp"` on
   the host and `ClpSync.exe --install "D:\VMShare\clipboard.clp"` in the
   guest, where both paths refer to the same shared file.

   Installation configures automatic startup and requests a service start.
   The service runs as LocalSystem to obtain session tokens; each worker runs
   with the signed-in user's credentials and accesses the share as that user.
4. To stop and remove the service, run `ClpSync.exe --uninstall` from an
   elevated prompt. Alternatively, `ClpSync.exe --run "\\server\share\clipboard.clp"`
   runs a worker in the current session until the console is closed.

The existing shared file is applied when a worker starts; if it does not exist,
the first available supported clipboard is saved. Subsequent local clipboard
changes are published and other workers poll for them. Concurrent changes use
last-writer-wins semantics. If the share is temporarily unavailable, workers
retry. The service retries starting workers when sessions become active.

The NT-format `.clp` file contains Unicode and ANSI text, DIB images, locale,
and the registered HTML and Rich Text formats when available, up to 16 MiB.
Other formats, including file transfers and GDI/metafile handles, are not
synchronized. An unsupported-only or empty clipboard does not erase the shared
file. The file is not encrypted: it can contain sensitive clipboard data, and
anyone with write access can change every participating clipboard. Restrict
share and filesystem permissions to trusted users and secure the network.
