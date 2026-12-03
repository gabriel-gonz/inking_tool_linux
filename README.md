# inking_tool_linux
- similar to Windows powerpoint_inking_toolbar tool

## instruction
To use the toolbar on linux mint:

Dependences
```shell
sudo apt update && sudo apt install -y python3-tk xdotool
```

1. Create file inkingToolbar.desktop in Desktop, On file paste this and save:

```
[Desktop Entry]
Type=Application
Name=InkingTool
Exec=python3 /ruta/a/tu/script.py #path of script
Icon=utilities
Terminal=false
```

2. we give permission to execute

```shell
chmod +x inkingToolbar.desktop
```
3. Right, To double-click and open toolbar
