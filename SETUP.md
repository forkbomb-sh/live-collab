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

## Online mode (no VPN, no Radmin)

Instead of Radmin you can use a tiny free relay on Cloudflare. You set it up **once**, and only **you** (the host) need to. Your friend needs nothing except the updated mod.

**1. Make a free Cloudflare account** at dash.cloudflare.com/sign-up (no card needed).

**2. Install Node.js** (a tool Cloudflare's deploy command needs). In PowerShell:

```powershell
winget install OpenJS.NodeJS.LTS
```

Close PowerShell and open a new one.

**3. Deploy the relay.** Go to the `relay` folder inside the project and run:

```powershell
cd $HOME\Downloads\live-collab\live-collab\relay
npm install
npx wrangler login
npx wrangler deploy
```

- `wrangler login` opens your browser. Click **Allow**.
- The first time, `deploy` asks you to **pick a workers.dev name**. Pick anything short (like `sveta`). **That is your Cloudflare name. Remember it.** (If you already have one it just uses it.)
- If it asks anything else, press Enter to accept.
- At the end it prints a link like `https://gd-collab-relay.sveta.workers.dev`. Open it in your browser. If it says **GD Live Collab relay is running.** you're done.

**4. Update the mod.** Push the new files and download the new build like before (Part 1, steps 5 to 7). **Both of you** need the new `.geode` file.

**5. Use it:**

- **You:** open the level in the editor, press the green button, type your **Cloudflare name** (like `sveta`), and press **Host Online**. You get an invite like `sveta/KQ7M2X`. Press **Copy** and send it to your friend.
- **Your friend:** Create > **Join Friend**, paste the invite, press **Join**.

(The old **Host (Radmin)** button still works if you ever want it.)

---

## Good to know

- **Only you (the host) need to keep the editor open.** If you leave the editor (or use Save and Play), the session ends. Your level keeps everything built so far.
- Changes show up about **one ping** after they're made (small levels check every few frames; bigger levels check a bit less often so your game doesn't lag).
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
