"""PyInstaller 打包入口：以包上下文调用 analyzer.__main__:main"""
from analyzer.__main__ import main

raise SystemExit(main())
