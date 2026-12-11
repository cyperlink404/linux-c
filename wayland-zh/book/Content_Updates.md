# 内容更新

## 概述

在 Wayland 协议中，请求是异步的，但在合成器收到这些请求时它们会立即生效。然而，某些针对表面的请求并不会立即应用，而是被双缓冲以允许进行原子化的修改。这些双缓冲的修改通过 `wl_surface.commit` 请求提交，从而产生一次内容更新（Content Update）。

内容更新封装了所有双缓冲的状态变更，可以由合成器应用。在考虑子表面（subsurface）时，复杂度便随之而来，子表面可以运行在同步模式下。当子表面处于同步模式时，其内容更新必须与其父表面的状态以原子方式一起应用。这种同步行为可以扩展到整个子表面树，子代子表面会从其父代继承同步行为。

在历史上，来自同步子表面的内容更新会在提交时被合并到父表面的待处理状态中。然而，约束（constraints）的引入——它可以延迟内容更新的应用——要求一种更为复杂的模型。这催生了按表面排队的内容更新模型，不同队列之间存在依赖关系。这种排队模型在向后兼容方面保持了对早期"在提交时将内容更新合并到父表面待处理状态"方式的支持。

核心协议使用按表面排队的机制来定义内容更新的语义，但不需要支持约束的合成器可以采用更简单的遗留模型，即同步子表面的状态直接合并到父表面的待处理状态中。

## 规则

核心协议在 `wl_subsurface` 和 `wl_surface.commit` 中规定了相应的行为。这些行为可以归纳为以下规则：

1. 内容更新（CU）包含表面的所有双缓冲状态以及其直接子表面中选定的状态。

2. 实际处于同步状态的表面会创建同步内容更新（SCU），否则创建异步内容更新（DCU）。

3. 当一个 CU 被创建时，它会对同一队列中前一个 CU（如果存在）产生一个依赖。

4. 当一个 CU 被创建时，它会对直接子表面中那些"不可达"的最后那个 SCU（如果存在）产生一个依赖。

5. CU 及其依赖关系构成一个有向无环图（DAG），其中 CU 是节点，依赖关系是边。

6. 从队列前端开始，直到遇到第一个 SCU 或到达队列尾部的所有 DCU，都是候选者。

7. 如果从一个候选者出发可达的最大 DAG（候选 DAG）不包含任何约束，则该 DAG 可以被应用。

8. DAG 通过递归地应用一个没有依赖的 CU 并将其从 DAG 中移除，来实现原子的应用。

9. 表面在跟随其父表面之后，从"实际同步"转变为"实际异步"。

10. 当一个表面转变为"实际异步"时，其队列中所有不能被某个 DCU 到达的 SCU 都会变为 DCU。

## 示例

这些示例有助于建立关于内容更新实际行为的直觉。它们涵盖了有趣的边界情况，例如带有约束的子表面，以及从同步子表面到异步子表面的转换。

在以下所有示例中，表面 T1 指一个顶层表面，SS1 指 T1 的子表面，SS2 指 SS1 的子表面。

### 图例

![图例](images/content-updates/content-update-legend.png)

### 简单的异步情况

1. SS2 实际处于异步状态并提交。这会产生异步内容更新（DCU） _1_。

   ![简单的异步情况 - 状态 1](images/content-updates/simple-desynchronized-state-1.png)

2. DCU *1* 是一个候选者，从 DCU *1* 可达的候选 DAG 只有 DCU *1* 本身。DCU *1* 以及该候选 DAG 不包含任何约束，因此可以被应用。

   ![简单的异步情况 - 状态 2](images/content-updates/simple-desynchronized-state-2.png)

3. 候选 DAG 中的内容更新会以原子方式应用到该表面。

   ![简单的异步情况 - 状态 3](images/content-updates/simple-desynchronized-state-3.png)

4. T1 提交了一个带有 *buffer-sync* 约束的 DCU。它是候选者，但其 DAG 包含约束，因此不能被应用。

   ![简单的异步情况 - 状态 4](images/content-updates/simple-desynchronized-state-4.png)

5. T1 提交了另一个 CU(DCU *3*)，它被添加到队列末尾，并对前一个 CU（DCU *2*）产生依赖。DCU *2* 和 DCU *3* 都是候选者，但两个 DAG 都包含带有约束的 DCU *2*，因此都不能被应用。

   ![简单的异步情况 - 状态 5](images/content-updates/simple-desynchronized-state-5.png)

6. 当约束被清除后，两个 DAG 都可以以原子方式应用到该表面（可以只应用 *2*，也可以同时应用 *2* 和 *3*）。

   ![简单的异步情况 - 状态 6](images/content-updates/simple-desynchronized-state-6.png)

### 简单的同步情况

1. SS1 和 SS2 实际处于同步状态。SS2 提交了 SCU _1_。

   ![简单的同步情况 - 状态 1](images/content-updates/simple-synchronized-state-1.png)

2. SS1 提交了 SCU _2_。SS2 这一直接子表面的队列中存在最后一个 SCU *1*，且该 SCU 不可达。这创建了一条从 SCU *2* 到 SCU *1* 的依赖。

   ![简单的同步情况 - 状态 2](images/content-updates/simple-synchronized-state-2.png)

3. SS1 提交了 SCU _3_。SS2 这一直接子表面的队列中存在最后一个 SCU *1*，但它已经被 SCU *2* 到达。因此不会创建指向 SCU *1* 的依赖。同时会创建一条指向同一队列前一个 CU（SCU *2*）的依赖。

   ![简单的同步情况 - 状态 3](images/content-updates/simple-synchronized-state-3.png)

4. T1 提交 DCU _4_。它是候选者，其 DAG 不包含任何约束，因此可以被应用。

   ![简单的同步情况 - 状态 4](images/content-updates/simple-synchronized-state-4.png)

5. DAG 以原子方式被应用到这些表面。

   ![简单的同步情况 - 状态 5](images/content-updates/simple-synchronized-state-5.png)

### 复杂的同步子表面情况 1

1. 每个 DCU（*1* 和 *6*）的候选 DAG 中都包含带有约束的 CU

   ![复杂的同步子表面情况 1 - 状态 1](images/content-updates/sync-subsurf-case1-1.png)

2. 等待直到 CU *1* 上的 *buffer-sync* 约束被清除后，CU *1* 的候选 DAG 中不再包含约束，可以被应用

   ![复杂的同步子表面情况 1 - 状态 2](images/content-updates/sync-subsurf-case1-2.png)

3. 这就留下了 CU *6* 的候选 DAG，其中仍然包含另一个带有 *buffer-sync* 约束的 CU

   ![复杂的同步子表面情况 1 - 状态 3](images/content-updates/sync-subsurf-case1-3.png)

4. 等待直到 CU *6* 上的 *buffer-sync* 约束被清除后，_6_ 的候选 DAG 中不再包含带有约束的 CU，可以被应用。

   ![复杂的同步子表面情况 1 - 状态 4](images/content-updates/sync-subsurf-case1-4.png)

5. 队列中已没有 DCU，也没有剩余的约束。在没有新的 CU 提交的情况下，没有更多可应用的内容了。

   ![复杂的同步子表面情况 1 - 状态 5](images/content-updates/sync-subsurf-case1-5.png)

### 复杂的同步子表面情况 2

1. 两个 DCU（*1* 和 *6*）的可达 DAG 中都包含带有约束的 CU *1*

   ![复杂的同步子表面情况 2 - 状态 1](images/content-updates/sync-subsurf-case2-1.png)

2. 等待直到 *1* 上的 *buffer-sync* 约束被清除后，两个 DAG 都不再包含带有约束的 CU，可以以任意顺序应用

   ![复杂的同步子表面情况 2 - 状态 2](images/content-updates/sync-subsurf-case2-2.png)

3. 此后状态与上一种情况相同

   ![复杂的同步子表面情况 2 - 状态 3](images/content-updates/sync-subsurf-case2-3.png)

### 同步子表面转为异步子表面

1. 存在一个 DCU(*4*)，其可达 DAG 由于 CU *4* 包含约束而无法被应用

   ![同步子表面转为异步子表面 - 状态 1](images/content-updates/sync-to-desync-subsurf-1.png)

2. 表面 *SS1* 从实际同步状态转变为实际异步状态。SCU *2* 可以被 DCU *4* 到达，因此状态没有变化。

   ![同步子表面转为异步子表面 - 状态 2](images/content-updates/sync-to-desync-subsurf-2.png)

3. 表面 *SS1* 产生了一个新的 DCU(*5*)，但由于前一个 CU（*2*）是同步 CU，因此 *5* 不是候选者

   ![同步子表面转为异步子表面 - 状态 3](images/content-updates/sync-to-desync-subsurf-3.png)

### 同步转为异步的过渡

1. 存在四个 SCU，所有表面都实际处于同步状态。

   ![同步转为异步的过渡 - 状态 1](images/content-updates/sync-to-desync-transition-1.png)

2. 表面 *SS1* 转变为实际异步状态。由于 SCU *2* 不可被任何 DCU 到达，因此它变为 DCU

   ![同步转为异步的过渡 - 状态 2](images/content-updates/sync-to-desync-transition-2.png)

3. 表面 *SS2* 转变为实际异步状态。由于 SCU *3* 和 *4* 不可被任何 DCU 到达，因此它们变为 DCU。SCU *1* 可以被 DCU *2* 到达，因此不发生变化。

   ![同步转为异步的过渡 - 状态 3](images/content-updates/sync-to-desync-transition-3.png)
