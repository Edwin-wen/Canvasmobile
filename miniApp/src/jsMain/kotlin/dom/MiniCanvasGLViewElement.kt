package dom

import com.tencent.kuikly.core.render.web.runtime.miniapp.MiniGlobal
import com.tencent.kuikly.core.render.web.runtime.miniapp.core.NativeApi
import com.tencent.kuikly.core.render.web.runtime.miniapp.dom.MiniElement
import com.tencent.kuikly.core.render.web.runtime.miniapp.dom.MiniElementUtil

/**
 * Mini program canvas node (type="webgl")
 *
 * Reuses the canvas template alias ({_num: '15'}) built into the mini program runtime,
 * so there is no need to add a new template to `base.wxml`,
 * only the `type` attribute needs to be set to `webgl`.
 */
class MiniCanvasGLViewElement(
    nodeName: String = NODE_NAME,
    nodeType: Int = MiniElementUtil.ELEMENT_NODE
) : MiniElement(nodeName, nodeType) {

    /**
     * Canvas type, `webgl` means using the WebGL context
     */
    var canvasType: String
        get() = getAttribute(TYPE).unsafeCast<String?>() ?: ""
        set(value) {
            setAttribute(TYPE, value)
        }

    /**
     * Get the real canvas node through SelectorQuery,
     * the callback receives null when the node has not been rendered yet
     */
    fun queryCanvasNode(onResult: (dynamic) -> Unit) {
        createSelectorQuery().select("#$innerId").node().exec { result ->
            if (result == null || result[0] == null) {
                onResult(null)
            } else {
                onResult(result[0].node)
            }
        }
    }

    /**
     * 查询 canvas 在视口内的位置（用于把触摸的 clientX/clientY 换算成画布本地坐标）。
     * 查询失败时回调 (0, 0)，即按画布铺满页面处理。
     */
    fun queryCanvasRect(onResult: (left: Double, top: Double) -> Unit) {
        createSelectorQuery().select("#$innerId").boundingClientRect().exec { result ->
            val rect = if (result == null || result[0] == null) null else result[0]
            if (rect == null) {
                onResult(0.0, 0.0)
            } else {
                onResult((rect.left as Number).toDouble(), (rect.top as Number).toDouble())
            }
        }
    }

    /**
     * Get the SelectorQuery context of the current node;
     * if the node is inside a custom-wrapper, the component instance context must be used
     */
    private fun createSelectorQuery(): dynamic {
        var wrapperElement: MiniElement? = null
        var parent = parentElement.unsafeCast<MiniElement?>()
        while (parent != null) {
            if (parent.needCustomWrapper == true) {
                wrapperElement = parent
                break
            }
            parent = parent.parentElement.unsafeCast<MiniElement?>()
        }
        val context = if (wrapperElement != null) {
            MiniGlobal.globalThis.customWrapperCache.get("custom-${wrapperElement.innerId}")
        } else {
            NativeApi.plat
        }
        return context.createSelectorQuery()
    }

    companion object {
        const val NODE_NAME = "canvas"
        const val TYPE_WEBGL = "webgl"
        const val TYPE_2D = "2d"
        private const val TYPE = "type"
    }
}
