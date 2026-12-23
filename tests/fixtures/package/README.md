# 归档准备测试

`valid-deflate.zbox` 是独立 .NET ZipArchive 生成的固定合成夹具，SHA-256 `3ABD201A12541392581F2A571D83E186ECB1AA3F32F434F77A2CD47E7FD7D8D5`，包含 schema 1 测试清单、纯文本 `.exe` 占位和 UTF-8 文件名；从不执行。`generate.ps1` 仅用于开发时重新生成，测试/产品运行不调用 PowerShell/.NET。

其余 ZIP 由 C++ 测试的简单 stored-ZIP 构造器在独立临时目录生成，并对具体字段进行确定性变异。支持空 raw-deflate 及 data descriptor 的手写字节样本；不使用 miniz writer 产生其自身的全部输入。每轮保留 staging/keep.txt 作为不能删除的哨兵。

`package` CTest 链接无故障注入的 `zbox-package`；`package-fault` 重跑同一组检查，并额外验证内存快照独立于之后的源文件替换、写入异常清理、竞争文件不覆盖和未知文件残留报告。故障钩子只存在于 `ZBOX_PACKAGE_TESTING` 编译的独立库。真实硬链接、junction、文件共享锁和 ACL 检查不会用跳过伪装通过。

测试只清理自己创建的临时目录；失败清理中遇到未知文件的样本由测试自己移除，模块只报告残留。该组不模拟发行者签名，不执行载荷，不证明安装登记、断电恢复或满磁盘环境已通过。
