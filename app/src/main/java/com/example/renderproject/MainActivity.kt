package com.example.renderproject

import android.app.Activity
import android.content.res.AssetManager
import android.opengl.GLSurfaceView
import android.os.Bundle

class MainActivity : Activity() {

    private lateinit var glView: GLSurfaceView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        initAssetManager(assets)

        glView = GLSurfaceView(this)

        glView.setEGLContextClientVersion(3)

        glView.setRenderer(GLRenderer())

        setContentView(glView)
    }
    external fun initAssetManager(mgr: AssetManager)

    companion object {
        init {
            System.loadLibrary("RenderProject")
        }
    }

    override fun onPause() {
        super.onPause()
        glView.onPause()
    }

    override fun onResume() {
        super.onResume()
        glView.onResume()
    }
}