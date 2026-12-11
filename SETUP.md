# Live Collab: setup guide

You need **Geometry Dash 2.2091 with Geode 6.1 or newer** on both PCs.

---

## Part 1: Build the mod (you only, once)

GitHub builds the mod for you for free. You just upload these files.

**1. Install Git and the GitHub tool.** Open PowerShell and run:

```powershell
winget install --id Git.Git -e
winget install --id GitHub.cli -e
```

Then **close PowerShell and open a new one** so it picks them up.

**2. Log in to GitHub** (make a free account at github.com first if you don't have one):

```powershell
gh auth login
```

Pick **GitHub.com**, then **HTTPS**, then **Yes** (authenticate Git), then **Login with a web browser**. It shows a code: paste it into the page that opens.

**3. Tell Git your name** (just once, anything works):

```powershell
git config --global user.name "YourName"
git config --global user.email "you@example.com"
```

**4. Go to the mod folder.** If you unzipped it into Downloads:

```powershell
cd $HOME\Downloads\live-collab
```

**5. Upload it.** This creates the repo and pushes the files in one go:

```powershell
git init
git add .
git commit -m "Live Collab"
gh repo create live-collab --public --source . --push
```

**6. Wait for the build** (takes about 5 to 10 minutes):

```powershell
gh run watch
```

(Pick the run with the arrow keys and Enter. If it says there are no runs, wait 10 seconds and try again.)

When it says it finished with a green check, download the mod:

```powershell
gh run download --name live-collab --dir .\out
```

**7. Install it.** For the normal Steam install:

```powershell
Copy-Item .\out\*.geode "C:\Program Files (x86)\Steam\steamapps\common\Geometry Dash\geode\mods\"
```

(Installed GD somewhere else? Copy it into the `geode\mods` folder next to your GeometryDash.exe.)

**8. Send the `.geode` file to your friend** (Discord works). They put it in their own `geode\mods` folder. You **both need the exact same file**.

If the build shows a red X, run `gh run view --log-failed`, copy what it says and send it to Claude.

---

## Part 2: Radmin VPN (both of you, once)

Radmin VPN makes it look like you're on the same Wi-Fi.

1. Both download and install **Radmin VPN** from radmin-vpn.com (it's free).
2. **You (host):** click **Network > Create network**. Pick a name and password.
3. **Your friend:** click **Network > Join network** and type that same name and password.
4. Your Radmin IP is shown at the top of the Radmin window. It starts with **26.**

---

## Part 3: Build together

**You (host):**
1. Open your level in the editor.
2. Press the **green friends button** (top left, next to undo).
3. Press **Host**. If Windows asks about the firewall, click **Allow access**.
4. Send your friend the IP it shows (like `26.123.45.67`).

**Your friend:**
1. Go to **Create** and press **Join Friend** (bottom right).
2. Type your IP and press **Join**.
3. They land in the editor with your level loaded. It's also saved in their **My Levels**.

The text in the top left of the editor shows who placed, deleted or edited what, and when.
The green button > **Activity Log** shows the full history.

---

## Good to know

- **Only you (the host) need to keep the editor open.** If you leave the editor (or use Save and Play), the session ends. Your level keeps everything built so far.
- Your friend's changes appear about **twice a second**.
- **Changing colors, the song or level settings** quickly reloads the editor on the other person's side (their undo history resets).
- If you're both holding the **same object** at once, the last change wins.
- **Things look different on both screens?** Your friend can press the green button > **Resync** to get a fresh copy from you.
- **Friend can't connect?** Check that you're both green in Radmin. Then run this in PowerShell **as administrator** on the host PC:

  ```powershell
  New-NetFirewallRule -DisplayName "GD Live Collab" -Direction Inbound -Protocol TCP -LocalPort 7777 -Action Allow
  ```

## Updating the mod

When you get fixed files, copy them over the old ones in this folder, then:

```powershell
git add .
git commit -m "Update"
git push
gh run watch
gh run download --name live-collab --dir .\out-new
```

Then copy the new `.geode` into `geode\mods` for both of you again.
